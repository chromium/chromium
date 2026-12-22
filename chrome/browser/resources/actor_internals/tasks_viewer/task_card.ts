// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import './icons.html.js';

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {SurfaceType} from './actor_task.mojom-webui.js';
import type {Task} from './actor_task.mojom-webui.js';
import {getCss} from './task_card.css.js';
import {getHtml} from './task_card.html.js';
import {formatSurfaceType, getTaskSummary, getTaskTitle, LIFECYCLE_META} from './task_utils.js';
import type {StatusTone} from './task_utils.js';

interface TaskCardView {
  callerId: string;
  lifecycleLabel: string;
  showOpenTab: boolean;
  statusTone: StatusTone;
  summary: string;
  surfaceLabel: string;
  taskId: number;
  title: string;
}

const EMPTY_CARD_VIEW: TaskCardView = {
  callerId: '',
  lifecycleLabel: '',
  showOpenTab: false,
  statusTone: 'neutral',
  summary: '',
  surfaceLabel: '',
  taskId: 0,
  title: '',
};

export interface ActorTaskCardElement {
  $: {
    openButton: HTMLButtonElement,
  };
}

export class ActorTaskCardElement extends CrLitElement {
  static get is() {
    return 'actor-task-card';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      task: {type: Object},
      view_: {type: Object},
    };
  }

  accessor task: Task|null = null;
  protected accessor view_: TaskCardView = EMPTY_CARD_VIEW;

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (!changedProperties.has('task')) {
      return;
    }
    if (!this.task) {
      this.view_ = EMPTY_CARD_VIEW;
      return;
    }
    const meta = LIFECYCLE_META[this.task.lifecycle];
    this.view_ = {
      callerId: this.task.callerId.trim(),
      lifecycleLabel: meta.label,
      showOpenTab: this.task.surfaceType === SurfaceType.kTab,
      statusTone: meta.tone,
      summary: getTaskSummary(this.task),
      surfaceLabel: formatSurfaceType(this.task.surfaceType),
      taskId: this.task.id,
      title: getTaskTitle(this.task),
    };
  }

  focusOpenButton() {
    this.$.openButton.focus();
  }

  protected onOpenButtonClick_() {
    if (this.task) {
      this.fire('task-select', this.task.id);
    }
  }

  protected onOpenTabButtonClick_() {
    if (this.task) {
      this.fire('open-tab-click', this.task.id);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-task-card': ActorTaskCardElement;
  }
}

customElements.define(ActorTaskCardElement.is, ActorTaskCardElement);
