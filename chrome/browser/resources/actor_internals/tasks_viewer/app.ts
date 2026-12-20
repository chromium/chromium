// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert, assertNotReachedCase} from '//resources/js/assert.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {browserProxyFactory, Lifecycle, SurfaceType, UserRequestKind} from './actor_task.mojom-webui.js';
import type {Task, TaskListClientCallbackRouter} from './actor_task.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';

// Mojo mojo_base.mojom.JSTime encodes a null base::Time() as the Windows
// epoch.
const WINDOWS_EPOCH_MS = Date.UTC(1601, 0, 1);

export class ActorTaskViewerAppElement extends CrLitElement {
  static get is() {
    return 'actor-task-viewer-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      loading_: {type: Boolean},
      tasks_: {type: Array},
    };
  }

  protected accessor loading_: boolean = true;
  protected accessor tasks_: Task[] = [];

  private callbackRouter_: TaskListClientCallbackRouter|null = null;
  private listenerIds_: number[] = [];

  override connectedCallback() {
    super.connectedCallback();
    this.callbackRouter_ = browserProxyFactory.getInstance().callbackRouter;
    this.listenerIds_ = [
      this.callbackRouter_.onTasksSnapshot.addListener(
          this.onTasksSnapshot_.bind(this)),
      this.callbackRouter_.onTaskUpdated.addListener(
          this.onTaskUpdated_.bind(this)),
      this.callbackRouter_.onTaskRemoved.addListener(
          this.onTaskRemoved_.bind(this)),
    ];
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    assert(this.callbackRouter_);
    for (const id of this.listenerIds_) {
      this.callbackRouter_.removeListener(id);
    }
    this.listenerIds_ = [];
    this.callbackRouter_ = null;
  }

  private onTasksSnapshot_(tasks: Task[]) {
    this.tasks_ = tasks;
    this.loading_ = false;
  }

  private onTaskUpdated_(updated: Task) {
    const index = this.tasks_.findIndex(item => item.id === updated.id);
    this.tasks_ = index >= 0 ? this.tasks_.with(index, updated) :
                               [updated, ...this.tasks_];
  }

  private onTaskRemoved_(id: number) {
    this.tasks_ = this.tasks_.filter(task => task.id !== id);
  }

  protected formatLifecycle_(lifecycle: Lifecycle): string {
    switch (lifecycle) {
      case Lifecycle.kStarting:
        return 'Starting';
      case Lifecycle.kRunning:
        return 'Running';
      case Lifecycle.kPaused:
        return 'Paused';
      case Lifecycle.kNeedsUser:
        return 'Needs user';
      case Lifecycle.kUserInControl:
        return 'User in control';
      case Lifecycle.kSucceeded:
        return 'Succeeded';
      case Lifecycle.kFailed:
        return 'Failed';
      case Lifecycle.kCancelled:
        return 'Cancelled';
      default:
        assertNotReachedCase(lifecycle);
    }
  }

  protected formatSurfaceType_(surfaceType: SurfaceType): string {
    switch (surfaceType) {
      case SurfaceType.kNone:
        return 'Surface: None';
      case SurfaceType.kTab:
        return 'Surface: Tab';
      case SurfaceType.kHeadless:
        return 'Surface: Headless';
      default:
        assertNotReachedCase(surfaceType);
    }
  }

  protected formatUserRequestKind_(kind: UserRequestKind): string {
    switch (kind) {
      case UserRequestKind.kConfirmation:
        return 'Confirmation';
      case UserRequestKind.kReply:
        return 'Reply';
      case UserRequestKind.kActOnPage:
        return 'Act on page';
      case UserRequestKind.kSignIn:
        return 'Sign in';
      case UserRequestKind.kOther:
        return 'Other';
      default:
        assertNotReachedCase(kind);
    }
  }

  protected formatTime_(time: Date): string {
    const ms = time.getTime();
    return !Number.isFinite(ms) || ms <= WINDOWS_EPOCH_MS ? 'N/A' :
                                                            time.toISOString();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-task-viewer-app': ActorTaskViewerAppElement;
  }
}

customElements.define(ActorTaskViewerAppElement.is, ActorTaskViewerAppElement);
