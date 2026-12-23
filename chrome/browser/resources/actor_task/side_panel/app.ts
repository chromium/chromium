// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';

import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {Task, TaskListClientCallbackRouter} from '/actor_task/shared/actor_task.mojom-webui.js';
import {browserProxyFactory as taskListBrowserProxyFactory} from '/actor_task/shared/actor_task.mojom-webui.js';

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
    };
  }

  protected accessor currentTask_: Task|null = null;

  private taskListRouter_: TaskListClientCallbackRouter|null = null;
  private listenerIds_: number[] = [];

  override connectedCallback() {
    super.connectedCallback();
    const router = taskListBrowserProxyFactory.getInstance().callbackRouter;
    this.taskListRouter_ = router;
    this.listenerIds_ = [
      router.onTasksSnapshot.addListener((tasks: Task[]) => {
        this.currentTask_ = tasks[0] ?? null;
      }),
      router.onTaskUpdated.addListener((task: Task) => {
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

  protected onCloseClick_() {
    sidePanelBrowserProxyFactory.getInstance().handler.closeUI();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-task-app': ActorTaskAppElement;
  }
}

customElements.define(ActorTaskAppElement.is, ActorTaskAppElement);
