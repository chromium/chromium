// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './todo_item.js';
import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_collapse/cr_collapse.js';
import '//resources/cr_elements/cr_expand_button/cr_expand_button.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_toggle/cr_toggle.js';
import '//resources/cr_elements/icons.html.js';

import type {CrActionMenuElement} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {Time} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import {AutoTodoStatus, browserProxyFactory} from '../context_hub.mojom-webui.js';
import type {AutoTodoItem, SourceReference as ContextHubSourceReference} from '../context_hub.mojom-webui.js';
import {TaskStatus} from '../launchpad_types.mojom-webui.js';
import type {LaunchpadTask, TasksGenerationMetadata} from '../launchpad_types.mojom-webui.js';

import {getCss} from './ai_taskbox.css.js';
import {getHtml} from './ai_taskbox.html.js';

const GENERAL_FEEDBACK_FORM_URL = 'https://forms.gle/sfEC2J7QBuz6zmbD7';

interface TaskListItem {
  id: string;
  title: string;
  description: string;
  status: AutoTodoStatus;
  score: number;
  sourceReferences: ContextHubSourceReference[];
  actionableUrl: string|null;
}

function convertMojoTimeToDate(mojoTime: Time|null): Date|null {
  if (!mojoTime || mojoTime.internalValue <= 0n) {
    return null;
  }
  const unixEpochUs = mojoTime.internalValue - 11644473600000000n;
  return new Date(Number(unixEpochUs / 1000n));
}

function toAutoTodoStatus(status: TaskStatus): AutoTodoStatus {
  switch (status) {
    case TaskStatus.kCompleted:
      return AutoTodoStatus.kCompleted;
    case TaskStatus.kDismissed:
      return AutoTodoStatus.kDismissed;
    case TaskStatus.kActive:
      return AutoTodoStatus.kActive;
    default:
      assertNotReachedCase(status);
  }
}

function launchpadTasksToTaskListItems(tasks: LaunchpadTask[]): TaskListItem[] {
  return tasks.map(task => ({
                     id: task.id,
                     title: task.title,
                     description: task.description,
                     status: toAutoTodoStatus(task.status),
                     score: task.score,
                     sourceReferences: task.sourceReferences,
                     actionableUrl: task.actionableUrl,
                   }));
}

function firstPartyAutoTodosToTaskListItems(items: AutoTodoItem[]):
    TaskListItem[] {
  const tasks: TaskListItem[] = [];
  for (const item of items) {
    if (item.data.firstParty) {
      tasks.push({
        id: item.id,
        title: item.title,
        description: item.description,
        status: item.status,
        score: item.score,
        sourceReferences: item.data.firstParty.sourceReferences,
        actionableUrl: item.data.firstParty.actionableUrl,
      });
    }
  }
  return tasks;
}

function compareTasks(a: TaskListItem, b: TaskListItem): number {
  return b.score - a.score || a.title.localeCompare(b.title);
}

function filterTasks(
    tasks: TaskListItem[], status: AutoTodoStatus): TaskListItem[] {
  return tasks.filter(task => task.status === status).sort(compareTasks);
}

export class AiTaskboxElement extends CrLitElement {
  static get is() {
    return 'ai-taskbox';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      feedbackModeEnabled_: {type: Boolean},
      todos: {type: Array},
      completedTodos: {type: Array},
      dismissedTodos: {type: Array},
      isGeneratingGmailTodos_: {type: Boolean},
      hasGmailGenerationError_: {type: Boolean},
      hasGeneratedGmail_: {type: Boolean},
      isCompletedExpanded_: {type: Boolean},
      isDismissedExpanded_: {type: Boolean},
      lastGmailGenerationTime_: {type: Object},
      feedbacks_: {type: Object},
    };
  }

  accessor todos: TaskListItem[]|null = null;
  accessor completedTodos: TaskListItem[]|null = null;
  accessor dismissedTodos: TaskListItem[]|null = null;
  protected accessor feedbacks_: Map<string, boolean> = new Map();
  protected readonly autoTodosEnabled_: boolean =
      loadTimeData.valueExists('kAutoTodos') &&
      loadTimeData.getBoolean('kAutoTodos');
  protected accessor feedbackModeEnabled_: boolean = true;

  protected accessor isGeneratingGmailTodos_: boolean = false;
  protected accessor hasGmailGenerationError_: boolean = false;
  protected accessor hasGeneratedGmail_: boolean = false;
  protected accessor isCompletedExpanded_: boolean = false;
  protected accessor isDismissedExpanded_: boolean = false;
  protected accessor lastGmailGenerationTime_: Date|null = null;

  protected readonly launchpadEnabled_: boolean =
      loadTimeData.valueExists('kLaunchpad') &&
      loadTimeData.getBoolean('kLaunchpad');
  protected readonly clearAllTodosTooltip_: string =
      'clears all todos and any context. regeneration after clearing may ' +
      'result in previously dismissed/cleared todos';

  private listenerIds_: number[] = [];
  private updateTimerId_: number|null = null;
  // Guards against stale `getTasks()` task lists when a newer `onTasksChanged`
  // notification, `generateTasks()` result, or reconnect supersedes it.
  private launchpadLoadEpoch_: number = 0;
  // Guards against stale `generateTasks()` replies across disconnect/reconnect.
  private launchpadGenerateEpoch_: number = 0;
  // Guards against stale `getTasks()` generation metadata when an observer
  // event or local `generateTasks()` starts before `getTasks()` resolves.
  private launchpadGenerationStateEpoch_: number = 0;
  // Tracks the lifecycle of the local `generateTasks()` RPC relative to
  // `onTasksGenerationStateChanged` observer updates so an observer-completed
  // cycle or newer remote generation is not clobbered by a late RPC reply.
  private launchpadGeneratePhase_: 'none'|'pending'|'started'|'completed' =
      'none';
  private remoteLaunchpadGenerating_: boolean = false;
  private remoteLaunchpadHasError_: boolean = false;

  override connectedCallback() {
    super.connectedCallback();
    if (this.launchpadEnabled_ || this.autoTodosEnabled_) {
      // Update the "Last updated" status every minute.
      this.updateTimerId_ =
          window.setInterval(() => this.requestUpdate(), 60000);
      const {callbackRouter} = browserProxyFactory.getInstance();
      if (this.launchpadEnabled_) {
        this.listenerIds_.push(callbackRouter.onTasksChanged.addListener(
            (tasks: LaunchpadTask[]) => {
              this.launchpadLoadEpoch_++;
              this.updateTasks_(launchpadTasksToTaskListItems(tasks));
            }));
        this.listenerIds_.push(
            callbackRouter.onTasksGenerationStateChanged.addListener(
                (metadata: TasksGenerationMetadata) => {
                  this.launchpadGenerationStateEpoch_++;
                  this.applyLaunchpadMetadata_(metadata);
                }));
        this.fetchLaunchpadTasks_();
      } else {
        this.listenerIds_.push(callbackRouter.onAutoTodosChanged.addListener(
            (todos: AutoTodoItem[]) => {
              this.updateTasks_(firstPartyAutoTodosToTaskListItems(todos));
            }));
        this.listenerIds_.push(
            callbackRouter.onFirstPartyAutoTodosGenerationStateChanged
                .addListener((isGenerating: boolean) => {
                  this.isGeneratingGmailTodos_ = isGenerating;
                  if (isGenerating) {
                    this.hasGmailGenerationError_ = false;
                  } else if (!this.hasGmailGenerationError_) {
                    this.lastGmailGenerationTime_ = new Date();
                    this.hasGeneratedGmail_ = true;
                  }
                }));
        this.fetchAutoTodos_();
      }
    }
  }

  private updateTasks_(tasks: TaskListItem[]) {
    this.todos = filterTasks(tasks, AutoTodoStatus.kActive);
    this.completedTodos = filterTasks(tasks, AutoTodoStatus.kCompleted);
    this.dismissedTodos = filterTasks(tasks, AutoTodoStatus.kDismissed);
  }

  private applyLaunchpadMetadata_(metadata: TasksGenerationMetadata) {
    this.remoteLaunchpadGenerating_ = metadata.isGenerating;
    this.remoteLaunchpadHasError_ = metadata.hasError;
    if (metadata.isGenerating) {
      if (this.launchpadGeneratePhase_ === 'pending') {
        this.launchpadGeneratePhase_ = 'started';
      }
    } else if (this.launchpadGeneratePhase_ === 'started') {
      this.launchpadGeneratePhase_ = 'completed';
    }
    this.lastGmailGenerationTime_ =
        convertMojoTimeToDate(metadata.lastGenerationTime);
    this.hasGeneratedGmail_ = this.lastGmailGenerationTime_ !== null;
    this.syncLaunchpadGeneratingState_();
  }

  private syncLaunchpadGeneratingState_() {
    this.isGeneratingGmailTodos_ = this.remoteLaunchpadGenerating_ ||
        this.launchpadGeneratePhase_ !== 'none';
    this.hasGmailGenerationError_ =
        this.isGeneratingGmailTodos_ ? false : this.remoteLaunchpadHasError_;
  }

  private async fetchLaunchpadTasks_() {
    if (!this.isConnected) {
      return;
    }
    const loadEpoch = ++this.launchpadLoadEpoch_;
    const generationStateEpoch = ++this.launchpadGenerationStateEpoch_;
    try {
      const {tasks, metadata} =
          await browserProxyFactory.getInstance().handler.getTasks();
      if (!this.isConnected) {
        return;
      }
      if (loadEpoch === this.launchpadLoadEpoch_) {
        this.updateTasks_(launchpadTasksToTaskListItems(tasks));
      }
      if (generationStateEpoch === this.launchpadGenerationStateEpoch_) {
        this.applyLaunchpadMetadata_(metadata);
      }
    } catch (e) {
      if (!this.isConnected ||
          (loadEpoch !== this.launchpadLoadEpoch_ &&
           generationStateEpoch !== this.launchpadGenerationStateEpoch_)) {
        return;
      }
      console.error('Failed to fetch Launchpad tasks:', e);
    }
  }

  private async fetchAutoTodos_() {
    try {
      const [
        {
          firstPartyTodos,
          firstPartyMetadata,
        },
        {feedbacks},
      ] =
          await Promise.all([
            browserProxyFactory.getInstance().handler.getAutoTodos(),
            browserProxyFactory.getInstance().handler.getTodoFeedbacks(),
          ]);
      this.hasGmailGenerationError_ = firstPartyMetadata.hasError;
      this.lastGmailGenerationTime_ =
          convertMojoTimeToDate(firstPartyMetadata.lastGenerationTime);
      this.hasGeneratedGmail_ = this.lastGmailGenerationTime_ !== null;
      const feedbackMap = new Map<string, boolean>();
      for (const feedback of feedbacks) {
        feedbackMap.set(feedback.todoId, feedback.liked);
      }
      this.feedbacks_ = feedbackMap;

      this.updateTasks_(firstPartyAutoTodosToTaskListItems(firstPartyTodos));
    } catch (e) {
      console.error('Failed to fetch auto todos:', e);
    }
  }

  protected onFeedbackChanged_(
      e: CustomEvent<{todoId: string, liked: boolean|null}>) {
    const {todoId, liked} = e.detail;
    const newFeedbackMap = new Map(this.feedbacks_);
    if (liked === null) {
      newFeedbackMap.delete(todoId);
    } else {
      newFeedbackMap.set(todoId, liked);
    }
    this.feedbacks_ = newFeedbackMap;
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.launchpadEnabled_) {
      this.launchpadLoadEpoch_++;
      this.launchpadGenerateEpoch_++;
      this.launchpadGenerationStateEpoch_++;
      this.launchpadGeneratePhase_ = 'none';
      this.remoteLaunchpadGenerating_ = false;
      this.remoteLaunchpadHasError_ = false;
      this.syncLaunchpadGeneratingState_();
    }
    if (this.updateTimerId_ !== null) {
      window.clearInterval(this.updateTimerId_);
      this.updateTimerId_ = null;
    }
    this.listenerIds_.forEach(
        id => browserProxyFactory.getInstance().callbackRouter.removeListener(
            id));
    this.listenerIds_ = [];
  }

  protected onFeedbackModeToggleChange_(e: CustomEvent<boolean>) {
    this.feedbackModeEnabled_ = e.detail;
  }

  protected onGeneralFeedbackClick_() {
    window.open(GENERAL_FEEDBACK_FORM_URL, '_blank');
  }

  protected onCompletedExpandedChanged_(e: CustomEvent<{value: boolean}>) {
    this.isCompletedExpanded_ = e.detail.value;
  }

  protected onDismissedExpandedChanged_(e: CustomEvent<{value: boolean}>) {
    this.isDismissedExpanded_ = e.detail.value;
  }

  protected async onGenerateGmailTodosClick_() {
    if (this.launchpadEnabled_) {
      await this.generateLaunchpadTasks_();
      return;
    }
    if (!this.autoTodosEnabled_ || this.isGeneratingGmailTodos_) {
      return;
    }
    this.isGeneratingGmailTodos_ = true;
    this.hasGmailGenerationError_ = false;
    try {
      const {success} = await browserProxyFactory.getInstance()
                            .handler.generateFirstPartyAutoTodos();
      this.hasGmailGenerationError_ = !success;
      if (success) {
        this.hasGeneratedGmail_ = true;
        this.lastGmailGenerationTime_ = new Date();
      }
    } catch (e) {
      console.error('Failed to generate auto todos:', e);
      this.hasGmailGenerationError_ = true;
    } finally {
      this.isGeneratingGmailTodos_ = false;
    }
  }

  private shouldApplyGenerateTasksReply_(): boolean {
    return this.launchpadGeneratePhase_ !== 'completed' &&
        !this.remoteLaunchpadGenerating_;
  }

  private async generateLaunchpadTasks_() {
    if (!this.isConnected || this.isGeneratingGmailTodos_) {
      return;
    }
    const generateEpoch = ++this.launchpadGenerateEpoch_;
    this.launchpadGeneratePhase_ = 'pending';
    this.launchpadGenerationStateEpoch_++;
    this.syncLaunchpadGeneratingState_();
    try {
      const {tasks} =
          await browserProxyFactory.getInstance().handler.generateTasks();
      if (!this.isConnected || generateEpoch !== this.launchpadGenerateEpoch_) {
        return;
      }
      if (this.shouldApplyGenerateTasksReply_()) {
        this.remoteLaunchpadHasError_ = tasks === null;
        if (tasks !== null) {
          this.launchpadLoadEpoch_++;
          this.updateTasks_(launchpadTasksToTaskListItems(tasks));
          this.hasGeneratedGmail_ = true;
          this.lastGmailGenerationTime_ = new Date();
        }
      }
    } catch (e) {
      if (!this.isConnected || generateEpoch !== this.launchpadGenerateEpoch_) {
        return;
      }
      console.error('Failed to generate Launchpad tasks:', e);
      if (this.shouldApplyGenerateTasksReply_()) {
        this.remoteLaunchpadHasError_ = true;
      }
    } finally {
      if (this.isConnected && generateEpoch === this.launchpadGenerateEpoch_) {
        this.launchpadGeneratePhase_ = 'none';
        this.syncLaunchpadGeneratingState_();
      }
    }
  }

  protected getFormattedTimeAgo_(date: Date|null): string {
    if (!date) {
      return 'Click the refresh icon to generate';
    }
    const now = Date.now();
    const diffMs = Math.max(0, now - date.getTime());
    const diffSec = Math.floor(diffMs / 1000);
    const diffMin = Math.floor(diffSec / 60);
    const diffHours = Math.floor(diffMin / 60);
    const diffDays = Math.floor(diffHours / 24);

    if (diffMin < 1) {
      return 'Last updated just now';
    }
    if (diffHours < 1) {
      return diffMin === 1 ? 'Last updated 1 minute ago' :
                             `Last updated ${diffMin} minutes ago`;
    }
    if (diffDays < 1) {
      return diffHours === 1 ? 'Last updated 1 hour ago' :
                               `Last updated ${diffHours} hours ago`;
    }
    return diffDays === 1 ? 'Last updated 1 day ago' :
                            `Last updated ${diffDays} days ago`;
  }

  protected onWorkspaceMenuClick_(e: Event) {
    e.stopPropagation();
    this.shadowRoot?.querySelector<CrActionMenuElement>('#workspaceMenu')
        ?.showAt(e.currentTarget as HTMLElement);
  }

  protected async onClearWorkspaceTodosClick_() {
    if (this.launchpadEnabled_ || !this.autoTodosEnabled_ ||
        this.isGeneratingGmailTodos_) {
      return;
    }
    this.shadowRoot?.querySelector<CrActionMenuElement>('#workspaceMenu')
        ?.close();
    try {
      const {success} = await browserProxyFactory.getInstance()
                            .handler.clearFirstPartyAutoTodos();
      if (success) {
        this.todos = null;
        this.completedTodos = null;
        this.dismissedTodos = null;
        this.hasGeneratedGmail_ = false;
        this.lastGmailGenerationTime_ = null;
        this.hasGmailGenerationError_ = false;
      }
    } catch (e) {
      console.error('Failed to clear todos:', e);
    }
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ai-taskbox': AiTaskboxElement;
  }
}

customElements.define(AiTaskboxElement.is, AiTaskboxElement);
