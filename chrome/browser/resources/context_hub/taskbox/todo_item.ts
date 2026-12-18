// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import '//resources/cr_elements/icons.html.js';
import '../icons.html.js';

import type {CrActionMenuElement} from '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import {assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {OpenWindowProxyImpl} from '//resources/js/open_window_proxy.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {browserProxyFactory as launchpadBrowserProxyFactory, MAX_URLS_TO_OPEN_IN_TAB_GROUP} from '../launchpad.mojom-webui.js';
import {TaskStatus} from '../launchpad_types.mojom-webui.js';
import type {LaunchpadTask, SourceReference} from '../launchpad_types.mojom-webui.js';

import {getCss} from './todo_item.css.js';
import {getHtml} from './todo_item.html.js';

const ENTRY_LIKED = 'entry.1262687224';
const ENTRY_DETAILS = 'entry.809272442';

// Only web pages are openable, matching the browser-side filter in
// `PageHandler::OpenUrlsInTabGroup()`.
function isWebUrl(url: string): boolean {
  if (!url) {
    return false;
  }
  try {
    const {protocol} = new URL(url);
    return protocol === 'https:' || protocol === 'http:';
  } catch {
    return false;
  }
}

function areStringArraysEqual(a: string[], b: string[]): boolean {
  if (a.length !== b.length) {
    return false;
  }
  for (let i = 0; i < a.length; i++) {
    if (a[i] !== b[i]) {
      return false;
    }
  }
  return true;
}

type OpenTabAction =|{kind: 'url', label: string, url: string}|
    {kind: 'view-references', label: string, urls: string[]};

interface BrowserTaskActionItem {
  label: string;
  url: string;
  prompt: string;
}

function extractReferenceUrls(references: SourceReference[]): string[] {
  const urls: string[] = [];
  for (const ref of references) {
    let url = '';
    if (ref.gmail) {
      url = ref.gmail.messageUrl;
    } else if (ref.chromeHistoryEntry) {
      url = ref.chromeHistoryEntry.url;
    }
    if (isWebUrl(url)) {
      urls.push(url);
    }
  }
  return urls;
}

export interface TodoItemElement {
  $: {
    menu: CrActionMenuElement,
  };
}

export class TodoItemElement extends CrLitElement {
  static get is() {
    return 'todo-item';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      model: {type: Object},
      liked: {type: Boolean},
      feedbackMode: {type: Boolean},
      disable_state_mgmt: {type: Boolean},
      disableRunTask: {type: Boolean},
      disable_feedback: {type: Boolean},
      isRunningTask_: {type: Boolean},
      isUpdatingStatus_: {type: Boolean},
      isUpdatingFeedback_: {type: Boolean},
      isCheckCircleHovered_: {type: Boolean},
      referenceUrls_: {type: Array},
      openTabAction_: {type: Object},
      browserTaskAction_: {type: Object},
    };
  }

  accessor model: LaunchpadTask = {
    id: '',
    title: '',
    description: '',
    status: TaskStatus.kActive,
    score: 0,
    sourceReferences: [],
    actions: [],
    deadlineLabel: '',
  };
  accessor liked: boolean|null = null;
  accessor feedbackMode: boolean = false;
  accessor disable_state_mgmt: boolean = false;
  accessor disableRunTask: boolean = false;
  accessor disable_feedback: boolean = false;
  protected accessor isRunningTask_: boolean = false;
  private accessor isUpdatingStatus_: boolean = false;
  private accessor isUpdatingFeedback_: boolean = false;
  private accessor isCheckCircleHovered_: boolean = false;
  private accessor referenceUrls_: string[] = [];
  protected accessor openTabAction_: OpenTabAction|null = null;
  protected accessor browserTaskAction_: BrowserTaskActionItem|null = null;

  private readonly launchpadEnabled_: boolean =
      loadTimeData.valueExists('kLaunchpad') &&
      loadTimeData.getBoolean('kLaunchpad');
  private readonly canActOnWeb_: boolean = this.launchpadEnabled_ &&
      loadTimeData.valueExists('can_act_on_web') &&
      loadTimeData.getBoolean('can_act_on_web');
  private readonly bugReportUrl_: string =
      loadTimeData.valueExists('kBugReportUrl') ?
      loadTimeData.getString('kBugReportUrl').trim() :
      '';
  private readonly taskLevelFeedbackFormUrl_: string =
      loadTimeData.valueExists('kTaskLevelFeedbackFormUrl') ?
      loadTimeData.getString('kTaskLevelFeedbackFormUrl').trim() :
      '';
  // Guards against stale feedback IPC settlement clearing locks or mutating
  // state after the item's task `id` changes or the element disconnects.
  private feedbackRequestEpoch_: number = 0;

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.feedbackRequestEpoch_++;
    this.isUpdatingFeedback_ = false;
    this.isCheckCircleHovered_ = false;
  }

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    const modelChanged = changedProperties.has('model');
    if (modelChanged) {
      const nextReferenceUrls =
          extractReferenceUrls(this.model.sourceReferences || []);
      if (!areStringArraysEqual(this.referenceUrls_, nextReferenceUrls)) {
        this.referenceUrls_ = nextReferenceUrls;
      }
      this.updateActions_();
    }
    const previousModel = changedProperties.get('model');
    const idChanged = modelChanged && previousModel?.id !== this.model.id;
    if (idChanged) {
      this.feedbackRequestEpoch_++;
      this.isUpdatingFeedback_ = false;
    }
    if (idChanged ||
        (modelChanged && previousModel?.status !== this.model.status) ||
        changedProperties.has('disable_state_mgmt')) {
      this.isCheckCircleHovered_ = false;
    }
  }

  protected isHistoryItem_(): boolean {
    return this.model.status === TaskStatus.kCompleted ||
        this.model.status === TaskStatus.kDismissed;
  }

  protected isStateMgmtDisabled_(): boolean {
    return this.disable_state_mgmt || this.isUpdatingStatus_;
  }

  protected hasViewSource_(): boolean {
    return this.referenceUrls_.length > 0;
  }

  protected showDeadlineChip_(): boolean {
    return !this.isHistoryItem_() && !!this.model.deadlineLabel;
  }

  protected getCheckCircleIcon_(): string {
    if (this.model.status === TaskStatus.kCompleted ||
        (this.isCheckCircleHovered_ && !this.isStateMgmtDisabled_())) {
      return 'cr:check-circle';
    }
    return 'context-hub:radio-button-unchecked';
  }

  protected onCheckCircleMouseenter_() {
    this.isCheckCircleHovered_ = true;
  }

  protected onCheckCircleMouseleave_() {
    this.isCheckCircleHovered_ = false;
  }

  protected getThumbsUpIcon_(): string {
    return this.liked === true ? 'cr:thumb-up-filled' : 'cr:thumb-up';
  }

  protected getThumbsDownIcon_(): string {
    return this.liked === false ? 'cr:thumb-down-filled' : 'cr:thumb-down';
  }

  isUpdatingFeedback(): boolean {
    return this.isUpdatingFeedback_;
  }

  protected isFeedbackDisabled_(): boolean {
    return this.disable_feedback || this.isUpdatingFeedback_;
  }

  protected async onThumbsUpClick_(e: Event) {
    await this.onThumbClick_(e, true);
  }

  protected async onThumbsDownClick_(e: Event) {
    await this.onThumbClick_(e, false);
  }

  private async onThumbClick_(e: Event, like: boolean) {
    e.stopPropagation();
    const taskId = this.model.id;
    if (!this.launchpadEnabled_ || !taskId || this.isFeedbackDisabled_()) {
      return;
    }

    const requestEpoch = ++this.feedbackRequestEpoch_;
    const prevLiked = this.liked;
    const nextLiked: boolean|null = prevLiked === like ? null : like;
    this.liked = nextLiked;
    // Notify parent synchronously before awaiting IPC so its feedback epoch
    // immediately supersedes any in-flight `getTaskFeedbacks()` request.
    this.fire('feedback-changed', {todoId: taskId, liked: nextLiked});
    this.isUpdatingFeedback_ = true;
    let succeeded = false;
    try {
      const {success} = nextLiked === null ?
          await launchpadBrowserProxyFactory.getInstance()
              .handler.deleteTaskFeedback(taskId) :
          await launchpadBrowserProxyFactory.getInstance()
              .handler.setTaskFeedback({
                taskId,
                liked: nextLiked,
              });
      if (!success && requestEpoch === this.feedbackRequestEpoch_) {
        console.error(
            nextLiked === null ? 'Failed to delete task feedback.' :
                                 'Failed to set task feedback.');
      }
      succeeded = success;
    } catch (err) {
      if (requestEpoch === this.feedbackRequestEpoch_) {
        console.error(
            nextLiked === null ? 'Failed to delete task feedback:' :
                                 'Failed to set task feedback:',
            err);
      }
    } finally {
      if (requestEpoch === this.feedbackRequestEpoch_) {
        this.isUpdatingFeedback_ = false;
      }
    }

    if (requestEpoch !== this.feedbackRequestEpoch_ || !this.isConnected ||
        this.model.id !== taskId || this.liked !== nextLiked) {
      return;
    }

    if (!succeeded) {
      this.liked = prevLiked;
      this.fire('feedback-changed', {todoId: taskId, liked: prevLiked});
      return;
    }

    if (nextLiked === null || !isWebUrl(this.taskLevelFeedbackFormUrl_)) {
      return;
    }

    const scoreStr =
        this.model.score !== null && this.model.score !== undefined ?
        this.model.score.toFixed(2) :
        '';
    const actionUrl =
        this.openTabAction_?.kind === 'url' ? this.openTabAction_.url : '';
    const details = [
      this.model.title,
      this.model.description,
      actionUrl,
      scoreStr,
    ].join(' / ');

    const formUrl = new URL(this.taskLevelFeedbackFormUrl_);
    formUrl.searchParams.set('usp', 'pp_url');
    formUrl.searchParams.set(ENTRY_LIKED, nextLiked ? 'Liked' : 'Disliked');
    formUrl.searchParams.set(ENTRY_DETAILS, details);
    window.open(formUrl.toString(), '_blank');
  }

  protected hasBugReportUrl_(): boolean {
    return isWebUrl(this.bugReportUrl_);
  }

  protected onMenuFeedbackClick_(e: Event) {
    e.stopPropagation();
    this.$.menu.close();
    if (this.isFeedbackDisabled_() || !this.hasBugReportUrl_()) {
      return;
    }
    OpenWindowProxyImpl.getInstance().openUrl(this.bugReportUrl_);
  }

  protected async onMenuCompleteClick_(e: Event) {
    await this.onMenuStatusClick_(e, TaskStatus.kCompleted);
  }

  protected onMenuViewSourceClick_(e: Event) {
    e.stopPropagation();
    this.$.menu.close();
    this.openUrlsIndividually_(this.referenceUrls_);
  }

  protected async onCheckCircleClick_(e: Event) {
    e.stopPropagation();
    const nextStatus = this.model.status === TaskStatus.kCompleted ?
        TaskStatus.kActive :
        TaskStatus.kCompleted;
    await this.updateTaskStatus_(nextStatus);
  }

  protected async onUndoButtonClick_(e: Event) {
    e.stopPropagation();
    await this.updateTaskStatus_(TaskStatus.kActive);
  }

  protected async onDismissButtonClick_(e: Event) {
    await this.onMenuStatusClick_(e, TaskStatus.kDismissed);
  }

  protected async onMenuMarkActiveButtonClick_(e: Event) {
    await this.onMenuStatusClick_(e, TaskStatus.kActive);
  }

  private async onMenuStatusClick_(e: Event, status: TaskStatus) {
    e.stopPropagation();
    if (this.isStateMgmtDisabled_()) {
      return;
    }
    this.$.menu.close();
    await this.updateTaskStatus_(status);
  }

  protected onMoreButtonClick_(e: Event) {
    e.stopPropagation();
    this.$.menu.showAt(e.currentTarget as HTMLElement);
  }

  private async updateTaskStatus_(status: TaskStatus) {
    if (!this.launchpadEnabled_ || !this.model.id || this.disable_state_mgmt ||
        this.isUpdatingStatus_) {
      return;
    }
    const taskId = this.model.id;
    const previousStatus = this.model.status;
    this.isUpdatingStatus_ = true;
    this.isCheckCircleHovered_ = false;
    const statusPromise =
        launchpadBrowserProxyFactory.getInstance()
            .handler.updateTaskStatus(taskId, status)
            .then(({success}) => {
              if (!success) {
                console.error('Failed to update task status.');
              }
              return success;
            });
    this.fire('task-status-updating', {
      taskId,
      previousStatus,
      newStatus: status,
      promise: statusPromise,
    });
    try {
      await statusPromise;
    } catch (err) {
      console.error('Failed to update task status:', err);
    } finally {
      this.isUpdatingStatus_ = false;
    }
  }

  protected async onOpenTabClick_(e: Event) {
    e.stopPropagation();
    if (!this.openTabAction_) {
      return;
    }
    switch (this.openTabAction_.kind) {
      case 'url':
        OpenWindowProxyImpl.getInstance().openUrl(this.openTabAction_.url);
        return;
      case 'view-references':
        await this.openUrlsInTabGroup_(this.openTabAction_.urls);
        return;
      default:
        assertNotReachedCase(this.openTabAction_);
    }
  }

  protected async onRunTaskButtonClick_(e: Event) {
    e.stopPropagation();
    if (!this.canActOnWeb_ || !this.browserTaskAction_ || this.disableRunTask ||
        this.isRunningTask_) {
      return;
    }
    const {prompt, url} = this.browserTaskAction_;
    const fullPrompt = prompt.includes(url) ? prompt : `${prompt} ${url}`;
    await this.runBrowserTaskPrompt_(fullPrompt);
  }

  private async runBrowserTaskPrompt_(prompt: string) {
    this.isRunningTask_ = true;
    try {
      const {success} =
          await launchpadBrowserProxyFactory.getInstance().handler.runTask(
              prompt);
      if (!success) {
        console.error('Failed to run todo task.');
      }
    } catch (err) {
      console.error('Failed to run todo task:', err);
    } finally {
      this.isRunningTask_ = false;
    }
  }

  private async openUrlsInTabGroup_(urls: string[]) {
    if (urls.length === 0) {
      return;
    }

    if (this.launchpadEnabled_) {
      const groupLabel = this.model.title || 'Related Tabs';
      try {
        const {success} = await launchpadBrowserProxyFactory.getInstance()
                              .handler.openUrlsInTabGroup(groupLabel, urls);
        if (success) {
          return;
        }
      } catch (err) {
        console.error('Failed to open tabs in group:', err);
      }
    }

    // Fallback to opening individual tabs.
    this.openUrlsIndividually_(urls);
  }

  private openUrlsIndividually_(urls: string[]) {
    for (const url of urls.slice(0, MAX_URLS_TO_OPEN_IN_TAB_GROUP)) {
      OpenWindowProxyImpl.getInstance().openUrl(url);
    }
  }

  private updateActions_() {
    let openTabAction: OpenTabAction|null = null;
    let browserTaskAction: BrowserTaskActionItem|null = null;

    // The server emits at most one action per task, so only inspect the first
    // entry.
    const action = this.model.actions?.[0];
    if (action) {
      const label = action.label.trim();
      if (action.payload.humanAction) {
        const url = action.payload.humanAction.targetUrl;
        if (isWebUrl(url)) {
          openTabAction = {
            kind: 'url',
            label: label || 'Open tab',
            url,
          };
        }
      } else if (action.payload.viewReferencesAction) {
        const urls = extractReferenceUrls(
            action.payload.viewReferencesAction.references);
        if (urls.length > 0) {
          openTabAction = {
            kind: 'view-references',
            label: label || (urls.length === 1 ? 'Open tab' : 'Open tabs'),
            urls,
          };
        }
      } else if (action.payload.browserTaskAction) {
        const url = action.payload.browserTaskAction.targetUrl;
        const prompt = action.payload.browserTaskAction.actionPrompt.trim();
        if (isWebUrl(url) && prompt) {
          openTabAction = {
            kind: 'url',
            label: label || 'Open tab',
            url,
          };
          if (this.canActOnWeb_) {
            browserTaskAction = {
              label: label ? `Run task: ${label}` : 'Run task',
              url,
              prompt,
            };
          }
        }
      }
    }

    this.openTabAction_ = openTabAction;
    this.browserTaskAction_ = browserTaskAction;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'todo-item': TodoItemElement;
  }
}

customElements.define(TodoItemElement.is, TodoItemElement);
