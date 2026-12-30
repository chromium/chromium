// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import './todo_item.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_collapse/cr_collapse.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/cr_toast/cr_toast.js';
import '//resources/cr_elements/icons.html.js';
import '../icons.html.js';

import type {CrToastElement} from '//resources/cr_elements/cr_toast/cr_toast.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {Time} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import {browserProxyFactory} from '../launchpad.mojom-webui.js';
import {TaskStatus} from '../launchpad_types.mojom-webui.js';
import type {LaunchpadTask, TaskFeedback, TasksGenerationMetadata} from '../launchpad_types.mojom-webui.js';

import {getCss} from './ai_taskbox.css.js';
import {getHtml} from './ai_taskbox.html.js';
import type {TodoItemElement} from './todo_item.js';

function convertMojoTimeToDate(mojoTime: Time|null): Date|null {
  if (!mojoTime || mojoTime.internalValue <= 0n) {
    return null;
  }
  const unixEpochUs = mojoTime.internalValue - 11644473600000000n;
  const date = new Date(Number(unixEpochUs / 1000n));
  return Number.isNaN(date.getTime()) ? null : date;
}

function compareTasks(a: LaunchpadTask, b: LaunchpadTask): number {
  return b.score - a.score || a.title.localeCompare(b.title);
}

function filterTasks(
    tasks: LaunchpadTask[], status: TaskStatus): LaunchpadTask[] {
  return tasks.filter(task => task.status === status).sort(compareTasks);
}

interface GreetingParts {
  prefix: string;
  countText?: string;
  suffix?: string;
}

interface EmptyCardConfig {
  circleClass: string;
  icon: string;
  title: string;
  subtitle: string;
  showRefresh: boolean;
  showCloverBg: boolean;
}

export interface AiTaskboxElement {
  $: {
    undoToast: CrToastElement,
  };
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
      feedbackModeEnabled: {type: Boolean},
      todos: {type: Array},
      completedTodos: {type: Array},
      dismissedTodos: {type: Array},
      isGeneratingGmailTodos_: {type: Boolean},
      hasGmailGenerationError_: {type: Boolean},
      isCompletedExpanded_: {type: Boolean},
      isDismissedExpanded_: {type: Boolean},
      lastGmailGenerationTime_: {type: Object},
      feedbacks_: {type: Object},
      undoToastMessage_: {type: String},
      isUndoingStatus_: {type: Boolean},
    };
  }

  accessor todos: LaunchpadTask[]|null = null;
  accessor completedTodos: LaunchpadTask[]|null = null;
  accessor dismissedTodos: LaunchpadTask[]|null = null;
  accessor feedbackModeEnabled: boolean = true;
  protected accessor feedbacks_: Map<string, boolean> = new Map();

  protected accessor isGeneratingGmailTodos_: boolean = false;
  private accessor hasGmailGenerationError_: boolean = false;
  private accessor isCompletedExpanded_: boolean = false;
  private accessor isDismissedExpanded_: boolean = false;
  private accessor lastGmailGenerationTime_: Date|null = null;
  protected accessor undoToastMessage_: string = '';
  protected accessor isUndoingStatus_: boolean = false;

  protected readonly launchpadEnabled_: boolean =
      loadTimeData.valueExists('kLaunchpad') &&
      loadTimeData.getBoolean('kLaunchpad');
  private readonly userGivenName_: string =
      loadTimeData.valueExists('userGivenName') ?
      loadTimeData.getString('userGivenName').trim() :
      '';

  private listenerIds_: number[] = [];
  private updateTimerId_: number|null = null;
  // Guards against stale `getTasks()` task lists when a newer `onTasksChanged`
  // notification or reconnect supersedes it.
  private launchpadLoadEpoch_: number = 0;
  // Guards against stale `getTaskFeedbacks()` replies when a newer fetch
  // starts or the element disconnects/reconnects.
  private launchpadFeedbackEpoch_: number = 0;
  // Tracks per-task local feedback edits by sequence number so mid-fetch thumb
  // clicks on one task override only that task when `getTaskFeedbacks()`
  // settles, without discarding other fetched ratings or letting pre-fetch
  // edits survive a newer `onTasksChanged()` reload.
  private feedbackEditSeq_: number = 0;
  private feedbackEditSeqByTaskId_: Map<string, number> = new Map();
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
  private pendingUndo_: {
    taskId: string,
    previousStatus: TaskStatus,
    newStatus: TaskStatus,
  }|null = null;
  private undoStatusEpoch_: number = 0;
  private taskStatusUpdateEpoch_: number = 0;

  override connectedCallback() {
    super.connectedCallback();
    if (this.launchpadEnabled_) {
      // Update the "Last updated" status every minute.
      this.updateTimerId_ =
          window.setInterval(() => this.requestUpdate(), 60000);
      const {callbackRouter} = browserProxyFactory.getInstance();
      this.listenerIds_.push(callbackRouter.onTasksChanged.addListener(
          (tasks: LaunchpadTask[]) => {
            this.launchpadLoadEpoch_++;
            this.updateTasks_(tasks);
            this.fetchLaunchpadFeedbacks_();
          }));
      this.listenerIds_.push(
          callbackRouter.onTasksGenerationStateChanged.addListener(
              (metadata: TasksGenerationMetadata) => {
                this.launchpadGenerationStateEpoch_++;
                this.applyLaunchpadMetadata_(metadata);
              }));
      this.listenerIds_.push(callbackRouter.onTaskFeedbacksChanged.addListener(
          (feedbacks: TaskFeedback[]) => {
            this.applyAuthoritativeFeedbacks_(feedbacks);
          }));
      this.fetchLaunchpadTasks_();
      this.fetchLaunchpadFeedbacks_();
    }
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    if (this.launchpadEnabled_) {
      this.launchpadLoadEpoch_++;
      this.launchpadFeedbackEpoch_++;
      this.feedbackEditSeqByTaskId_.clear();
      this.launchpadGenerateEpoch_++;
      this.launchpadGenerationStateEpoch_++;
      this.launchpadGeneratePhase_ = 'none';
      this.remoteLaunchpadGenerating_ = false;
      this.remoteLaunchpadHasError_ = false;
      this.syncLaunchpadGeneratingState_();
    }
    this.taskStatusUpdateEpoch_++;
    this.clearPendingUndo_(/*clearMessage=*/ true);
    if (this.updateTimerId_ !== null) {
      window.clearInterval(this.updateTimerId_);
      this.updateTimerId_ = null;
    }
    if (this.listenerIds_.length > 0) {
      const {callbackRouter} = browserProxyFactory.getInstance();
      this.listenerIds_.forEach(id => callbackRouter.removeListener(id));
      this.listenerIds_ = [];
    }
  }

  private updateTasks_(tasks: LaunchpadTask[]) {
    this.todos = filterTasks(tasks, TaskStatus.kActive);
    this.completedTodos = filterTasks(tasks, TaskStatus.kCompleted);
    this.dismissedTodos = filterTasks(tasks, TaskStatus.kDismissed);
    const activeTaskIds = new Set(tasks.map(task => task.id));
    for (const taskId of this.feedbackEditSeqByTaskId_.keys()) {
      if (!activeTaskIds.has(taskId)) {
        this.feedbackEditSeqByTaskId_.delete(taskId);
      }
    }
    let feedbacksPruned = false;
    for (const taskId of this.feedbacks_.keys()) {
      if (!activeTaskIds.has(taskId)) {
        feedbacksPruned = true;
        break;
      }
    }
    if (feedbacksPruned) {
      const nextFeedbacks = new Map<string, boolean>();
      for (const [taskId, liked] of this.feedbacks_) {
        if (activeTaskIds.has(taskId)) {
          nextFeedbacks.set(taskId, liked);
        }
      }
      this.feedbacks_ = nextFeedbacks;
    }
    if (this.pendingUndo_) {
      const {taskId, newStatus} = this.pendingUndo_;
      const pendingTask = tasks.find(task => task.id === taskId);
      if (!pendingTask ||
          (!this.isUndoingStatus_ && pendingTask.status !== newStatus)) {
        this.clearPendingUndo_();
      }
    }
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
        this.updateTasks_(tasks);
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

  private mergeLocalFeedbackOverride_(
      nextFeedbacks: Map<string, boolean>, todoId: string) {
    if (this.feedbacks_.has(todoId)) {
      nextFeedbacks.set(todoId, this.feedbacks_.get(todoId)!);
    } else {
      nextFeedbacks.delete(todoId);
    }
  }

  private applyAuthoritativeFeedbacks_(feedbacks: TaskFeedback[]) {
    this.launchpadFeedbackEpoch_++;
    const nextFeedbacks =
        new Map(feedbacks.map(feedback => [feedback.taskId, feedback.liked]));
    this.feedbackEditSeqByTaskId_.clear();
    for (const item of this.shadowRoot.querySelectorAll<TodoItemElement>(
             'todo-item')) {
      const todoId = item.model.id;
      if (todoId && item.isUpdatingFeedback()) {
        this.mergeLocalFeedbackOverride_(nextFeedbacks, todoId);
        this.feedbackEditSeqByTaskId_.set(todoId, ++this.feedbackEditSeq_);
      }
    }
    this.feedbacks_ = nextFeedbacks;
  }

  private async fetchLaunchpadFeedbacks_() {
    if (!this.isConnected) {
      return;
    }
    const feedbackEpoch = ++this.launchpadFeedbackEpoch_;
    const fetchStartEditSeq = this.feedbackEditSeq_;
    try {
      const {feedbacks} =
          await browserProxyFactory.getInstance().handler.getTaskFeedbacks();
      if (!this.isConnected || feedbackEpoch !== this.launchpadFeedbackEpoch_) {
        return;
      }
      const nextFeedbacks =
          new Map(feedbacks.map(feedback => [feedback.taskId, feedback.liked]));
      for (const [todoId, editSeq] of this.feedbackEditSeqByTaskId_) {
        if (editSeq > fetchStartEditSeq) {
          this.mergeLocalFeedbackOverride_(nextFeedbacks, todoId);
        } else {
          this.feedbackEditSeqByTaskId_.delete(todoId);
        }
      }
      this.feedbacks_ = nextFeedbacks;
    } catch (e) {
      if (!this.isConnected || feedbackEpoch !== this.launchpadFeedbackEpoch_) {
        return;
      }
      console.error('Failed to fetch Launchpad task feedbacks:', e);
    }
  }

  protected onFeedbackChanged_(
      e: CustomEvent<{todoId: string, liked: boolean|null}>) {
    const {todoId, liked} = e.detail;
    this.feedbackEditSeqByTaskId_.set(todoId, ++this.feedbackEditSeq_);
    const newFeedbackMap = new Map(this.feedbacks_);
    if (liked === null) {
      newFeedbackMap.delete(todoId);
    } else {
      newFeedbackMap.set(todoId, liked);
    }
    this.feedbacks_ = newFeedbackMap;
  }

  protected async onTaskStatusUpdating_(e: CustomEvent<{
    taskId: string,
    previousStatus: TaskStatus,
    newStatus: TaskStatus,
    promise: Promise<boolean>,
  }>) {
    const {taskId, previousStatus, newStatus, promise} = e.detail;
    const updateEpoch = ++this.taskStatusUpdateEpoch_;
    const loadEpoch = this.launchpadLoadEpoch_;
    let succeeded = false;
    try {
      succeeded = await promise;
    } catch {
      return;
    }
    if (!this.isConnected || !succeeded ||
        updateEpoch !== this.taskStatusUpdateEpoch_) {
      return;
    }
    if (newStatus !== TaskStatus.kCompleted &&
        newStatus !== TaskStatus.kDismissed) {
      if (this.pendingUndo_?.taskId === taskId) {
        this.clearPendingUndo_();
      }
      return;
    }
    if (this.todos !== null) {
      const targetList = newStatus === TaskStatus.kCompleted ?
          this.completedTodos :
          this.dismissedTodos;
      const taskExists = loadEpoch !== this.launchpadLoadEpoch_ ?
          (targetList?.some(task => task.id === taskId) ?? false) :
          (this.todos.some(task => task.id === taskId) ||
           (this.completedTodos?.some(task => task.id === taskId) ?? false) ||
           (this.dismissedTodos?.some(task => task.id === taskId) ?? false));
      if (!taskExists) {
        return;
      }
    }
    this.undoStatusEpoch_++;
    this.isUndoingStatus_ = false;
    this.pendingUndo_ = {taskId, previousStatus, newStatus};
    this.undoToastMessage_ = newStatus === TaskStatus.kCompleted ?
        '1 to-do marked as done' :
        '1 to-do dismissed';
    void this.$.undoToast.show();
  }

  protected async onUndoToastClick_() {
    if (!this.launchpadEnabled_ || !this.isConnected || !this.pendingUndo_ ||
        this.isUndoingStatus_) {
      return;
    }
    const undoEpoch = ++this.undoStatusEpoch_;
    const {taskId, previousStatus} = this.pendingUndo_;
    this.isUndoingStatus_ = true;
    try {
      const {success} =
          await browserProxyFactory.getInstance().handler.updateTaskStatus(
              taskId, previousStatus);
      if (!this.isConnected || undoEpoch !== this.undoStatusEpoch_) {
        return;
      }
      if (!success) {
        console.error('Failed to undo task status.');
        return;
      }
      this.pendingUndo_ = null;
      this.$.undoToast.hide();
    } catch (e) {
      if (this.isConnected && undoEpoch === this.undoStatusEpoch_) {
        console.error('Failed to undo task status:', e);
      }
    } finally {
      if (undoEpoch === this.undoStatusEpoch_) {
        this.isUndoingStatus_ = false;
      }
    }
  }

  private clearPendingUndo_(clearMessage = false) {
    this.undoStatusEpoch_++;
    this.isUndoingStatus_ = false;
    this.pendingUndo_ = null;
    if (clearMessage) {
      this.undoToastMessage_ = '';
    }
    if (this.hasUpdated) {
      this.$.undoToast.hide();
    }
  }

  protected onHistorySectionClick_(e: Event) {
    const section = (e.currentTarget as HTMLElement).dataset['section'];
    if (section === 'completed') {
      this.isCompletedExpanded_ = !this.isCompletedExpanded_;
    } else if (section === 'dismissed') {
      this.isDismissedExpanded_ = !this.isDismissedExpanded_;
    }
  }

  protected async onGenerateGmailTodosClick_() {
    if (!this.launchpadEnabled_) {
      return;
    }
    await this.generateLaunchpadTasks_();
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
      const {success} =
          await browserProxyFactory.getInstance().handler.generateTasks();
      if (!this.isConnected || generateEpoch !== this.launchpadGenerateEpoch_) {
        return;
      }
      if (this.shouldApplyGenerateTasksReply_()) {
        this.remoteLaunchpadHasError_ = !success;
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

  protected getTodosCount_(): number {
    return this.todos?.length || 0;
  }

  protected getHistorySections_() {
    return [
      {
        id: 'completed',
        sectionClass: 'completed-section',
        listClass: 'completed-todo-list',
        collapseId: 'completedCollapse',
        label: 'Completed',
        emptyCopy: 'To-dos you finish show up here.',
        items: this.completedTodos,
        expanded: this.isCompletedExpanded_,
      },
      {
        id: 'dismissed',
        sectionClass: 'dismissed-section',
        listClass: 'dismissed-todo-list',
        collapseId: 'dismissedCollapse',
        label: 'Dismissed',
        emptyCopy: 'To-dos you dismiss show up here.',
        items: this.dismissedTodos,
        expanded: this.isDismissedExpanded_,
      },
    ];
  }

  protected isInitialGenerating_(): boolean {
    return this.isGeneratingGmailTodos_ && this.getTodosCount_() === 0;
  }

  protected getGreetingParts_(): GreetingParts {
    const greetingPrefix =
        this.userGivenName_ ? `Hi ${this.userGivenName_}! ` : '';
    if (this.isInitialGenerating_()) {
      return {prefix: `${greetingPrefix}Finding your to-dos...`};
    }
    const count = this.getTodosCount_();
    if (count === 0) {
      if (this.hasGmailGenerationError_) {
        return {
          prefix: this.userGivenName_ ? `Hi ${this.userGivenName_}!` :
                                        'Your to-dos',
        };
      }
      return {prefix: `${greetingPrefix}You have `, countText: '0 to-dos'};
    }
    return {
      prefix: `${greetingPrefix}You have `,
      countText: `${count} ${count === 1 ? 'to-do' : 'to-dos'}`,
      suffix: ' to catch up on',
    };
  }

  protected getEmptyCardConfig_(): EmptyCardConfig {
    if (this.hasGmailGenerationError_) {
      return {
        circleClass: 'error',
        icon: 'cr:error',
        title: 'Couldn\'t load your to-dos',
        subtitle:
            'Check your connection or try refreshing again in a moment.',
        showRefresh: true,
        showCloverBg: false,
      };
    }
    if (this.lastGmailGenerationTime_ !== null) {
      return {
        circleClass: 'caught-up',
        icon: 'cr:check',
        title: 'You\'re all caught up',
        subtitle: 'New to-dos from your apps and tabs will show up here.',
        showRefresh: false,
        showCloverBg: true,
      };
    }
    return {
      circleClass: 'first-run',
      icon: 'context-hub:list',
      title: 'No to-dos yet',
      subtitle:
          'To-dos from your Gmail and Chrome activity will show up here ' +
          'once synced.',
      showRefresh: true,
      showCloverBg: false,
    };
  }

  protected getRefreshStatusText_(): string {
    if (this.isGeneratingGmailTodos_) {
      return 'Refreshing...';
    }
    if (this.hasGmailGenerationError_) {
      return 'Couldn\'t update';
    }
    return this.getFormattedTimeAgo_(this.lastGmailGenerationTime_);
  }

  private getFormattedTimeAgo_(date: Date|null): string {
    if (!date) {
      return 'Not updated yet';
    }
    const now = Date.now();
    const diffMs = Math.max(0, now - date.getTime());
    const diffSec = Math.floor(diffMs / 1000);
    const diffMin = Math.floor(diffSec / 60);
    const diffHours = Math.floor(diffMin / 60);
    const diffDays = Math.floor(diffHours / 24);

    if (diffMin < 1) {
      return 'Updated just now';
    }
    if (diffHours < 1) {
      return `Updated ${diffMin}m ago`;
    }
    if (diffDays < 1) {
      return `Updated ${diffHours}h ago`;
    }
    return `Updated ${diffDays}d ago`;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ai-taskbox': AiTaskboxElement;
  }
}

customElements.define(AiTaskboxElement.is, AiTaskboxElement);
