// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_button/cr_button.js';

import {assert} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import type {UserRequest, UserResponse} from '/actor_task/shared/actor_task.mojom-webui.js';
import {UserRequestKind} from '/actor_task/shared/actor_task.mojom-webui.js';

import {getCss} from './prompt_card.css.js';
import {getHtml} from './prompt_card.html.js';

export function isSupportedPromptRequest(request: UserRequest|null|undefined):
    request is UserRequest {
  return !!request && request.id !== 0 &&
      request.kind === UserRequestKind.kConfirmation &&
      request.options.length === 0;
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
      request: {type: Object},
    };
  }

  accessor disabled: boolean = false;
  accessor request: UserRequest|null = null;
  private submittedRequestIds_: Set<number> = new Set();

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (changedProperties.has('request') && this.request !== null) {
      assert(isSupportedPromptRequest(this.request));
    }
  }

  protected isSubmitted_(): boolean {
    return this.disabled ||
        (this.request !== null &&
         this.submittedRequestIds_.has(this.request.id));
  }

  protected getHeading_(): string {
    return this.request?.title.trim() ||
        loadTimeData.getString('promptConfirmTitle');
  }

  protected getMessage_(): string {
    return this.request?.message.trim() ?? '';
  }

  protected onApproveClick_() {
    this.submitConfirmation_(true);
  }

  protected onDeclineClick_() {
    this.submitConfirmation_(false);
  }

  private submitConfirmation_(approved: boolean) {
    if (!this.request || this.isSubmitted_()) {
      return;
    }
    const requestId = this.request.id;
    this.submittedRequestIds_.add(requestId);
    this.requestUpdate();
    const response: UserResponse = {
      requestId,
      data: {
        confirmation: {
          approval: approved ? {selectedOptionIndex: null} : null,
        },
      },
    };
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
