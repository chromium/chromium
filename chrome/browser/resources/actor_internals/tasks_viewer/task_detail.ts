// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';
import './icons.html.js';

import type {CrIconButtonElement} from '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {SurfaceType} from './actor_task.mojom-webui.js';
import type {Task} from './actor_task.mojom-webui.js';
import {getCss} from './task_detail.css.js';
import {getHtml} from './task_detail.html.js';
import {formatEntryTime, formatIsoTime, formatStartTime, formatSurfaceType, formatUserRequestKind, getTaskTitle, LIFECYCLE_META} from './task_utils.js';
import type {FormattedWorklogEntry, StatusTone} from './task_utils.js';

interface TaskDetailView {
  activityHeading: string;
  activityIcon: string;
  callerId: string;
  hasUserRequest: boolean;
  lifecycleLabel: string;
  outcomeCode: string;
  phase: string;
  showOpenTab: boolean;
  startTimeIso: string;
  startTimeText: string;
  statusTone: StatusTone;
  surfaceLabel: string;
  taskId: number;
  title: string;
  userRequestKindLabel: string;
  userRequestMessage: string;
  worklogItems: FormattedWorklogEntry[];
}

const EMPTY_DETAIL_VIEW: TaskDetailView = {
  activityHeading: '',
  activityIcon: '',
  callerId: '',
  hasUserRequest: false,
  lifecycleLabel: '',
  outcomeCode: '',
  phase: '',
  showOpenTab: false,
  startTimeIso: '',
  startTimeText: '',
  statusTone: 'neutral',
  surfaceLabel: '',
  taskId: 0,
  title: '',
  userRequestKindLabel: '',
  userRequestMessage: '',
  worklogItems: [],
};

export interface ActorTaskDetailElement {
  $: {
    backButton: CrIconButtonElement,
  };
}

export class ActorTaskDetailElement extends CrLitElement {
  static get is() {
    return 'actor-task-detail';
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
  protected accessor view_: TaskDetailView = EMPTY_DETAIL_VIEW;

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    if (!changedProperties.has('task')) {
      return;
    }
    if (!this.task) {
      this.view_ = EMPTY_DETAIL_VIEW;
      return;
    }
    const meta = LIFECYCLE_META[this.task.lifecycle];
    this.view_ = {
      activityHeading: meta.activityHeading,
      activityIcon: meta.activityIcon,
      callerId: this.task.callerId.trim(),
      hasUserRequest: Boolean(this.task.userRequest),
      lifecycleLabel: meta.label,
      outcomeCode: this.task.outcomeCode?.trim() || '',
      phase: this.task.phase?.trim() || '',
      showOpenTab: this.task.surfaceType === SurfaceType.kTab,
      startTimeIso: formatIsoTime(this.task.startTime),
      startTimeText: formatStartTime(this.task.startTime),
      statusTone: meta.tone,
      surfaceLabel: formatSurfaceType(this.task.surfaceType),
      taskId: this.task.id,
      title: getTaskTitle(this.task),
      userRequestKindLabel: this.task.userRequest ?
          formatUserRequestKind(this.task.userRequest.kind) :
          '',
      userRequestMessage: this.task.userRequest?.message.trim() || '',
      worklogItems: this.task.worklog.map(item => {
        return {
          isoTime: formatIsoTime(item.time),
          formattedTime: formatEntryTime(item.time),
          text: item.text,
        };
      }),
    };
  }

  focusBackButton() {
    this.$.backButton.focus();
  }

  protected onBackButtonClick_() {
    this.fire('back-click');
  }

  protected onOpenTabButtonClick_() {
    if (this.task) {
      this.fire('open-tab-click', this.task.id);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-task-detail': ActorTaskDetailElement;
  }
}

customElements.define(ActorTaskDetailElement.is, ActorTaskDetailElement);
