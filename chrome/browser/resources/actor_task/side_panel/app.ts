// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';

import {assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {Task, TaskListClientCallbackRouter} from '/actor_task/shared/actor_task.mojom-webui.js';
import {browserProxyFactory as taskListBrowserProxyFactory, Lifecycle} from '/actor_task/shared/actor_task.mojom-webui.js';

import {browserProxyFactory as sidePanelBrowserProxyFactory} from './actor_task_side_panel.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';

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
    };
  }

  protected accessor currentTask_: Task|null = null;
  protected accessor hasSnapshot_: boolean = false;

  private taskListRouter_: TaskListClientCallbackRouter|null = null;
  private listenerIds_: number[] = [];

  override connectedCallback() {
    super.connectedCallback();
    const router = taskListBrowserProxyFactory.getInstance().callbackRouter;
    this.taskListRouter_ = router;
    this.listenerIds_ = [
      router.onTasksSnapshot.addListener((tasks: Task[]) => {
        this.hasSnapshot_ = true;
        this.currentTask_ = tasks[0] ?? null;
      }),
      router.onTaskUpdated.addListener((task: Task) => {
        this.hasSnapshot_ = true;
        if (!this.currentTask_ || this.currentTask_.id === task.id) {
          this.currentTask_ = task;
        }
      }),
      router.onTaskRemoved.addListener((id: number) => {
        if (this.currentTask_?.id === id) {
          this.currentTask_ = null;
        }
      }),
    ];
    // `CrLitElement` renders synchronously in `super.connectedCallback()`, so
    // the content is ready to show.
    sidePanelBrowserProxyFactory.getInstance().handler.showUI();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.taskListRouter_) {
      for (const id of this.listenerIds_) {
        this.taskListRouter_.removeListener(id);
      }
      this.taskListRouter_ = null;
    }
    this.listenerIds_ = [];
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

  protected isRunning_(): boolean {
    return this.currentTask_?.lifecycle === Lifecycle.kRunning;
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
