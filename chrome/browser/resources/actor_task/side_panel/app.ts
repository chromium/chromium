// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';
import './prompt_card.js';

import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {Task, TaskListClientCallbackRouter, UserRequest, UserResponse} from '/actor_task/shared/actor_task.mojom-webui.js';
import {browserProxyFactory as taskListBrowserProxyFactory, Lifecycle} from '/actor_task/shared/actor_task.mojom-webui.js';

import type {PageCallbackRouter} from './actor_task_side_panel.mojom-webui.js';
import {browserProxyFactory as sidePanelBrowserProxyFactory} from './actor_task_side_panel.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import {isSupportedPromptRequest} from './prompt_card.js';

function isTerminalLifecycle(lifecycle: Lifecycle): boolean {
  switch (lifecycle) {
    case Lifecycle.kStarting:
    case Lifecycle.kRunning:
    case Lifecycle.kPaused:
    case Lifecycle.kNeedsUser:
    case Lifecycle.kUserInControl:
      return false;
    case Lifecycle.kSucceeded:
    case Lifecycle.kFailed:
    case Lifecycle.kCancelled:
      return true;
    default:
      assertNotReachedCase(lifecycle);
  }
}

export class ActorTaskAppElement extends CrLitElement {
  static get is() {
    return 'actor-task-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      currentTask_: {type: Object},
      hasSnapshot_: {type: Boolean},
      promptRequest_: {type: Object},
    };
  }

  protected accessor currentTask_: Task|null = null;
  protected accessor hasSnapshot_: boolean = false;
  protected accessor promptRequest_: UserRequest|null = null;

  // Tasks ordered most recently started first, matching `onTasksSnapshot`.
  private tasks_: Task[] = [];
  private selectedTaskId_: number|null = null;
  private submittedRequestIds_: Set<number> = new Set();
  private replyDrafts_: Map<number, string> = new Map();

  private sidePanelRouter_: PageCallbackRouter|null = null;
  private sidePanelListenerIds_: number[] = [];
  private taskListRouter_: TaskListClientCallbackRouter|null = null;
  private taskListListenerIds_: number[] = [];

  override connectedCallback() {
    super.connectedCallback();
    const sidePanelProxy = sidePanelBrowserProxyFactory.getInstance();
    this.sidePanelRouter_ = sidePanelProxy.callbackRouter;
    this.sidePanelListenerIds_ = [
      sidePanelProxy.callbackRouter.onSelectedTaskChanged.addListener(
          (taskId: number|null) => {
            this.selectedTaskId_ = taskId;
            this.updateCurrentTask_();
          }),
    ];

    const router = taskListBrowserProxyFactory.getInstance().callbackRouter;
    this.taskListRouter_ = router;
    this.taskListListenerIds_ = [
      router.onTasksSnapshot.addListener((tasks: Task[]) => {
        this.hasSnapshot_ = true;
        this.tasks_ = tasks.slice();
        this.updateCurrentTask_();
      }),
      router.onTaskUpdated.addListener((task: Task) => {
        this.hasSnapshot_ = true;
        const index = this.tasks_.findIndex(t => t.id === task.id);
        if (index >= 0) {
          this.tasks_[index] = task;
        } else {
          this.tasks_.unshift(task);
        }
        this.updateCurrentTask_();
      }),
      router.onTaskRemoved.addListener((id: number) => {
        this.tasks_ = this.tasks_.filter(t => t.id !== id);
        this.updateCurrentTask_();
      }),
    ];
    // `CrLitElement` renders synchronously in `super.connectedCallback()`, so
    // the content is ready to show.
    sidePanelProxy.handler.showUI();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.sidePanelRouter_) {
      for (const id of this.sidePanelListenerIds_) {
        this.sidePanelRouter_.removeListener(id);
      }
      this.sidePanelRouter_ = null;
    }
    this.sidePanelListenerIds_ = [];
    if (this.taskListRouter_) {
      for (const id of this.taskListListenerIds_) {
        this.taskListRouter_.removeListener(id);
      }
      this.taskListRouter_ = null;
    }
    this.taskListListenerIds_ = [];
  }

  private updateCurrentTask_() {
    let nextTask: Task|null = null;
    if (this.selectedTaskId_ !== null) {
      nextTask = this.tasks_.find(t => t.id === this.selectedTaskId_) ?? null;
    }
    if (!nextTask) {
      // Fallback when no selection has arrived yet or the selected task was
      // removed on the task-list pipe before the updated selection arrived on
      // the side-panel pipe: prefer needs-user, then non-terminal, then newest.
      nextTask =
          this.tasks_.find(t => t.lifecycle === Lifecycle.kNeedsUser) ??
          this.tasks_.find(t => !isTerminalLifecycle(t.lifecycle)) ??
          this.tasks_[0] ?? null;
    }
    this.currentTask_ = nextTask;
    this.promptRequest_ = isSupportedPromptRequest(nextTask?.userRequest) ?
        nextTask.userRequest :
        null;

    // Prune answered IDs and reply drafts that are no longer active on any
    // task so state stays bounded while surviving card unmounts.
    if (this.submittedRequestIds_.size > 0 || this.replyDrafts_.size > 0) {
      const activeIds = new Set<number>();
      for (const task of this.tasks_) {
        if (task.userRequest && task.userRequest.id !== 0) {
          activeIds.add(task.userRequest.id);
        }
      }
      for (const id of this.submittedRequestIds_) {
        if (!activeIds.has(id)) {
          this.submittedRequestIds_.delete(id);
        }
      }
      for (const id of this.replyDrafts_.keys()) {
        if (!activeIds.has(id)) {
          this.replyDrafts_.delete(id);
        }
      }
    }
  }

  protected getStatusText_(): string {
    if (!this.currentTask_) {
      return '';
    }
    switch (this.currentTask_.lifecycle) {
      case Lifecycle.kStarting:
        return loadTimeData.getString('statusStarting');
      case Lifecycle.kRunning:
        return loadTimeData.getString('statusRunning');
      case Lifecycle.kPaused:
        return loadTimeData.getString('statusPaused');
      case Lifecycle.kNeedsUser:
        return loadTimeData.getString('statusNeedsUser');
      case Lifecycle.kUserInControl:
        return loadTimeData.getString('statusUserInControl');
      case Lifecycle.kSucceeded:
        return loadTimeData.getString('statusSucceeded');
      case Lifecycle.kFailed:
        return loadTimeData.getString('statusFailed');
      case Lifecycle.kCancelled:
        return loadTimeData.getString('statusCancelled');
      default:
        assertNotReachedCase(this.currentTask_.lifecycle);
    }
  }

  protected hasControls_(): boolean {
    const controls = this.currentTask_?.allowedControls;
    return Boolean(
        controls &&
        (controls.pause || controls.takeOver || controls.resume ||
         controls.stop));
  }

  protected getReplyDraft_(): string {
    return this.promptRequest_ ?
        (this.replyDrafts_.get(this.promptRequest_.id) ?? '') :
        '';
  }

  protected isPromptSubmitted_(): boolean {
    return this.promptRequest_ !== null &&
        this.submittedRequestIds_.has(this.promptRequest_.id);
  }

  protected isRunning_(): boolean {
    return this.currentTask_?.lifecycle === Lifecycle.kRunning;
  }

  protected onReplyDraftChanged_(
      e: CustomEvent<{requestId: number, value: string}>) {
    assert(this.currentTask_);
    if (this.currentTask_.userRequest?.id !== e.detail.requestId) {
      return;
    }
    if (e.detail.value.length > 0) {
      this.replyDrafts_.set(e.detail.requestId, e.detail.value);
    } else {
      this.replyDrafts_.delete(e.detail.requestId);
    }
    this.requestUpdate();
  }

  protected onAnswerRequest_(e: CustomEvent<UserResponse>) {
    assert(this.currentTask_);
    if (this.currentTask_.userRequest?.id !== e.detail.requestId ||
        this.submittedRequestIds_.has(e.detail.requestId)) {
      return;
    }
    this.submittedRequestIds_.add(e.detail.requestId);
    this.requestUpdate();
    taskListBrowserProxyFactory.getInstance().handler.answerUserRequest(
        this.currentTask_.id, e.detail);
  }

  protected onCloseClick_() {
    sidePanelBrowserProxyFactory.getInstance().handler.closeUI();
  }

  protected onPauseClick_() {
    if (this.currentTask_) {
      taskListBrowserProxyFactory.getInstance().handler.pause(
          this.currentTask_.id);
    }
  }

  protected onTakeOverClick_() {
    if (this.currentTask_) {
      taskListBrowserProxyFactory.getInstance().handler.takeOver(
          this.currentTask_.id);
    }
  }

  protected onResumeClick_() {
    if (this.currentTask_) {
      taskListBrowserProxyFactory.getInstance().handler.resume(
          this.currentTask_.id);
    }
  }

  protected onStopClick_() {
    if (this.currentTask_) {
      taskListBrowserProxyFactory.getInstance().handler.stop(
          this.currentTask_.id);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-task-app': ActorTaskAppElement;
  }
}

customElements.define(ActorTaskAppElement.is, ActorTaskAppElement);
