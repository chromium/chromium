// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';

import {assert, assertNotReached, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {UserRequest, UserResponse} from '/actor_task/shared/actor_task.mojom-webui.js';
import {MAX_USER_REPLY_TEXT_BYTES, UserRequestKind} from '/actor_task/shared/actor_task.mojom-webui.js';

import {getCss} from './prompt_card.css.js';
import {getHtml} from './prompt_card.html.js';

const UTF8_ENCODER = new TextEncoder();

export function isSupportedPromptRequest(request: UserRequest|null|undefined):
    request is UserRequest {
  if (!request || request.id === 0) {
    return false;
  }
  switch (request.kind) {
    case UserRequestKind.kConfirmation:
    case UserRequestKind.kSignIn:
      return true;
    case UserRequestKind.kReply:
      return request.options.length > 0 || request.allowsFreeText;
    case UserRequestKind.kActOnPage:
    case UserRequestKind.kOther:
      return false;
    default:
      assertNotReachedCase(request.kind);
  }
}

export class ActorTaskPromptCardElement extends CrLitElement {
  static get is() {
    return 'actor-task-prompt-card';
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
      replyDraft: {type: String},
      request: {type: Object},
      replyText_: {type: String},
    };
  }

  accessor disabled: boolean = false;
  accessor replyDraft: string = '';
  accessor request: UserRequest|null = null;
  protected accessor replyText_: string = '';
  private submittedRequestIds_: Set<number> = new Set();
  private trimmedReply_: string = '';
  private trimmedReplyBytes_: number = 0;

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    let replyChanged = changedPrivateProperties.has('replyText_');
    if (changedProperties.has('request')) {
      if (this.request !== null) {
        assert(isSupportedPromptRequest(this.request));
      }
      const previousRequest = changedProperties.get('request');
      if (previousRequest?.id !== this.request?.id) {
        this.replyText_ = this.replyDraft;
        replyChanged = true;
      }
    }
    if (changedProperties.has('replyDraft') &&
        this.replyText_ !== this.replyDraft) {
      this.replyText_ = this.replyDraft;
      replyChanged = true;
    }
    if (replyChanged) {
      this.trimmedReply_ = this.replyText_.trim();
      this.trimmedReplyBytes_ = this.trimmedReply_.length > 0 ?
          UTF8_ENCODER.encode(this.trimmedReply_).length :
          0;
    }
  }

  protected isSubmitted_(): boolean {
    return this.disabled ||
        (this.request !== null &&
         this.submittedRequestIds_.has(this.request.id));
  }

  protected getHeading_(): string {
    assert(this.request);
    const title = this.request.title.trim();
    if (title) {
      return title;
    }
    switch (this.request.kind) {
      case UserRequestKind.kConfirmation:
        return loadTimeData.getString('promptConfirmTitle');
      case UserRequestKind.kSignIn:
        return loadTimeData.getString('promptSignInTitle');
      case UserRequestKind.kReply:
        return loadTimeData.getString('promptReplyTitle');
      case UserRequestKind.kActOnPage:
      case UserRequestKind.kOther:
        assertNotReached();
      default:
        assertNotReachedCase(this.request.kind);
    }
  }

  protected getMessage_(): string {
    return this.request?.message.trim() ?? '';
  }

  protected getOptions_(): string[] {
    return this.request?.options ?? [];
  }

  protected showsBinaryApproval_(): boolean {
    if (!this.request || this.request.options.length > 0) {
      return false;
    }
    return this.request.kind === UserRequestKind.kConfirmation ||
        this.request.kind === UserRequestKind.kSignIn;
  }

  protected showsReplyInput_(): boolean {
    return this.request?.kind === UserRequestKind.kReply &&
        this.request.allowsFreeText;
  }

  protected getApproveLabel_(): string {
    return this.request?.kind === UserRequestKind.kSignIn ?
        loadTimeData.getString('promptSignInApprove') :
        loadTimeData.getString('promptConfirmApprove');
  }

  protected getDeclineLabel_(): string {
    return this.request?.kind === UserRequestKind.kReply ?
        loadTimeData.getString('promptReplyDismiss') :
        loadTimeData.getString('promptConfirmDecline');
  }

  protected isReplyTooLong_(): boolean {
    return this.trimmedReplyBytes_ > MAX_USER_REPLY_TEXT_BYTES;
  }

  protected canSubmitReply_(): boolean {
    if (!this.showsReplyInput_() || this.isSubmitted_()) {
      return false;
    }
    return this.trimmedReply_.length > 0 &&
        !this.trimmedReply_.includes('\0') &&
        this.trimmedReplyBytes_ <= MAX_USER_REPLY_TEXT_BYTES;
  }

  protected onApproveClick_() {
    this.submitApproval_(null);
  }

  protected onDeclineClick_() {
    assert(this.request);
    if (this.isSubmitted_()) {
      return;
    }
    const requestId = this.request.id;
    switch (this.request.kind) {
      case UserRequestKind.kConfirmation:
        this.emitResponse_(requestId, {confirmation: {approval: null}});
        return;
      case UserRequestKind.kSignIn:
        this.emitResponse_(requestId, {signIn: {approval: null}});
        return;
      case UserRequestKind.kReply:
        this.emitResponse_(requestId, {reply: {payload: null}});
        return;
      case UserRequestKind.kActOnPage:
      case UserRequestKind.kOther:
        assertNotReached();
      default:
        assertNotReachedCase(this.request.kind);
    }
  }

  protected onOptionClick_(e: Event) {
    assert(this.request);
    if (this.isSubmitted_()) {
      return;
    }
    const index = Number((e.currentTarget as HTMLElement).dataset['index']);
    assert(
        Number.isInteger(index) && index >= 0 &&
        index < this.request.options.length);
    if (this.request.kind === UserRequestKind.kReply) {
      this.emitResponse_(
          this.request.id, {reply: {payload: {selectedOptionIndex: index}}});
      return;
    }
    this.submitApproval_(index);
  }

  protected onReplyInput_(e: Event) {
    assert(this.request);
    const value = (e.target as HTMLInputElement).value;
    this.replyText_ = value;
    this.fire('reply-draft-changed', {requestId: this.request.id, value});
  }

  protected onSendReplyClick_() {
    this.submitReply_();
  }

  protected onReplySubmit_(e: Event) {
    e.preventDefault();
    this.submitReply_();
  }

  private submitReply_() {
    assert(this.request);
    if (!this.canSubmitReply_()) {
      return;
    }
    this.emitResponse_(
        this.request.id, {reply: {payload: {replyText: this.trimmedReply_}}});
  }

  private submitApproval_(selectedOptionIndex: number|null) {
    assert(this.request);
    if (this.isSubmitted_()) {
      return;
    }
    const hasOptions = this.request.options.length > 0;
    assert(hasOptions === (selectedOptionIndex !== null));
    const approval = {selectedOptionIndex};
    switch (this.request.kind) {
      case UserRequestKind.kConfirmation:
        this.emitResponse_(this.request.id, {confirmation: {approval}});
        return;
      case UserRequestKind.kSignIn:
        this.emitResponse_(this.request.id, {signIn: {approval}});
        return;
      case UserRequestKind.kReply:
      case UserRequestKind.kActOnPage:
      case UserRequestKind.kOther:
        assertNotReached();
      default:
        assertNotReachedCase(this.request.kind);
    }
  }

  private emitResponse_(requestId: number, data: UserResponse['data']) {
    this.submittedRequestIds_.add(requestId);
    this.requestUpdate();
    const response: UserResponse = {requestId, data};
    this.fire('answer-request', response);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-task-prompt-card': ActorTaskPromptCardElement;
  }
}

customElements.define(
    ActorTaskPromptCardElement.is, ActorTaskPromptCardElement);
