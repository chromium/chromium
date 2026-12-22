// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';
import './icons.html.js';

import type {CrActionMenuElement} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';

import {browserProxyFactory as launchpadProxyFactory, MAX_URLS_TO_OPEN_IN_TAB_GROUP} from '../../launchpad.mojom-webui.js';
import {TaskStatus} from '../../launchpad_types.mojom-webui.js';
import type {LaunchpadTask, SourceReference} from '../../launchpad_types.mojom-webui.js';
import {WindowProxy} from '../../window_proxy.js';

import {LaunchpadUserAction, recordLaunchpadUserAction} from './launchpad_metrics.js';
import {getCss} from './launchpad_task_item.css.js';
import {getHtml} from './launchpad_task_item.html.js';
import {getValidatedLaunchpadHttpsUrl} from './launchpad_utils.js';

const COMPLETION_ANIMATION_TIMEOUT_MS = 300;

type StatusMutationState = 'idle'|'dismissing'|'completing'|'completed';

// Resolved action for the CTA pill: open a single tab or a tab group.
type OpenTabAction = {
  kind: 'url',
  label: string,
  url: string,
}|{
  kind: 'view-references',
  label: string,
  urls: string[],
};

// Only web pages are openable, matching the browser-side filter in
// `LaunchpadPageHandler::OpenUrlsInTabGroup()`.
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

function extractReferenceUrls(references: SourceReference[]): string[] {
  const urls = new Set<string>();
  for (const ref of references) {
    let url = '';
    if (ref.gmail) {
      url = ref.gmail.messageUrl;
    } else if (ref.chromeHistoryEntry) {
      url = ref.chromeHistoryEntry.url;
    }
    if (isWebUrl(url)) {
      urls.add(url);
    }
  }
  return [...urls];
}

function canActOnWeb(): boolean {
  return loadTimeData.valueExists('launchpadCanActOnWeb') &&
      loadTimeData.getBoolean('launchpadCanActOnWeb');
}

export interface LaunchpadTaskItemElement {
  $: {
    completeButton: CrIconButtonElement,
    ctaButton: CrButtonElement,
    description: HTMLElement,
    dismissButton: HTMLButtonElement,
    menu: CrActionMenuElement,
    menuCompleteButton: HTMLButtonElement,
    moreActionsButton: CrIconButtonElement,
    taskActions: HTMLElement,
    taskCard: HTMLElement,
    title: HTMLElement,
  };
}

/**
 * Displays a single task card row in the NTP Launchpad widget.
 */
export class LaunchpadTaskItemElement extends CrLitElement {
  static get is() {
    return 'ntp-launchpad-task-item';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      controlsDisabled: {type: Boolean},
      isRefreshing: {type: Boolean},
      task: {type: Object},
      browserTaskPrompt_: {type: String},
      bugReportUrl_: {type: String},
      isInvokingTask_: {type: Boolean},
      isMenuOpen_: {type: Boolean},
      isOpeningTabs_: {type: Boolean},
      openTabAction_: {type: Object},
      sourceUrls_: {type: Array},
      statusMutationState_: {type: String},
    };
  }

  // Disables all interactive task controls (e.g. when rendering sample tasks).
  accessor controlsDisabled: boolean = false;
  // Disables agent actuation and status mutations while the parent widget is
  // refreshing tasks.
  accessor isRefreshing: boolean = false;
  accessor task: LaunchpadTask = {
    id: '',
    title: '',
    description: '',
    status: TaskStatus.kActive,
    score: 0,
    sourceReferences: [],
    actions: [],
    deadlineLabel: '',
  };
  protected accessor browserTaskPrompt_: string = '';
  protected accessor bugReportUrl_: string = '';
  protected accessor isInvokingTask_: boolean = false;
  protected accessor isMenuOpen_: boolean = false;
  protected accessor isOpeningTabs_: boolean = false;
  protected accessor openTabAction_: OpenTabAction|null = null;
  protected accessor sourceUrls_: string[] = [];
  private accessor statusMutationState_: StatusMutationState = 'idle';
  private openTabsEpoch_: number = 0;
  private statusUpdateEpoch_: number = 0;
  private pendingCompletion_: {epoch: number, flush: () => void}|null = null;

  override disconnectedCallback() {
    super.disconnectedCallback();
    this.resetInFlightState_();
    this.closeMenu_();
  }

  // Recomputes derived action button state before rendering whenever `task`
  // changes, avoiding an extra update cycle. Also invalidates any in-flight
  // status mutation if `task` is reassigned to a different task ID.
  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    let taskIdChanged = false;
    if (changedProperties.has('task')) {
      const previousTask = changedProperties.get('task');
      taskIdChanged = Boolean(previousTask && previousTask.id !== this.task.id);
      if (taskIdChanged) {
        this.resetInFlightState_();
      }
      this.updateActions_();
    } else if (changedProperties.has('controlsDisabled')) {
      // `updateActions_()` gates `browserTaskAction` visibility on
      // `controlsDisabled` (to preview disabled autobrowse buttons in sample
      // mode), so recompute actions when it toggles without a `task` change.
      this.updateActions_();
    }
    if (this.isStatusMutationDisabled_() || taskIdChanged) {
      this.isMenuOpen_ = false;
    }
    this.bugReportUrl_ = getValidatedLaunchpadHttpsUrl('launchpadBugReportUrl');
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (!this.isMenuOpen_ && this.$.menu.open) {
      this.$.menu.close();
    }
  }

  protected getViewSourcesLabel_(): string {
    return this.sourceUrls_.length === 1 ? 'View source' : 'View sources';
  }

  protected hasTaskActions_(): boolean {
    return Boolean(this.browserTaskPrompt_ || this.openTabAction_);
  }

  protected isCompleting_(): boolean {
    return this.statusMutationState_ === 'completing' ||
        this.statusMutationState_ === 'completed';
  }

  protected isStatusMutationDisabled_(): boolean {
    return this.controlsDisabled || this.isRefreshing ||
        this.statusMutationState_ !== 'idle';
  }

  protected async onCompleteButtonClick_(e: Event) {
    e.stopPropagation();
    await this.updateTaskStatus_(TaskStatus.kCompleted);
  }

  protected onMoreActionsButtonClick_(e: Event) {
    e.stopPropagation();
    if (this.isStatusMutationDisabled_()) {
      return;
    }
    this.bugReportUrl_ = getValidatedLaunchpadHttpsUrl('launchpadBugReportUrl');
    this.$.menu.showAt(e.currentTarget as HTMLElement);
    this.isMenuOpen_ = true;
  }

  protected onMenuClose_() {
    this.isMenuOpen_ = this.$.menu.open;
  }

  protected async onMenuCompleteButtonClick_(e: Event) {
    e.stopPropagation();
    this.closeMenu_();
    await this.updateTaskStatus_(TaskStatus.kCompleted);
  }

  protected async onViewSourcesButtonClick_(e: Event) {
    e.stopPropagation();
    this.closeMenu_();
    await this.openReferenceUrls_(this.sourceUrls_);
  }

  protected onFileBugButtonClick_(e: Event) {
    e.stopPropagation();
    this.closeMenu_();
    if (!this.bugReportUrl_) {
      return;
    }
    this.fire('usage');
    WindowProxy.getInstance().open(this.bugReportUrl_);
  }

  protected async onDismissButtonClick_(e: Event) {
    e.stopPropagation();
    this.closeMenu_();
    await this.updateTaskStatus_(TaskStatus.kDismissed);
  }

  private closeMenu_() {
    this.isMenuOpen_ = false;
    if (this.hasUpdated && this.$.menu.open) {
      this.$.menu.close();
    }
  }

  private resetInFlightState_() {
    this.pendingCompletion_?.flush();
    this.openTabsEpoch_++;
    this.statusUpdateEpoch_++;
    this.isOpeningTabs_ = false;
    this.statusMutationState_ = 'idle';
  }

  private areAnimationsDisabled_(): boolean {
    return getComputedStyle(this)
               .getPropertyValue('--cr-animations-disabled')
               .trim() === '1' ||
        WindowProxy.getInstance()
            .matchMedia('(prefers-reduced-motion: reduce)')
            .matches;
  }

  private async waitForCompletionAnimation_(taskId: string, epoch: number):
      Promise<boolean> {
    if (!this.isConnected || this.areAnimationsDisabled_()) {
      return true;
    }
    let flushed = false;
    let settled = false;
    let timerId: number|null = null;
    let resolvePromise: ((shouldSendRpc: boolean) => void)|null = null;

    const cleanup = () => {
      this.$.completeButton.removeEventListener('animationend', onAnimationEnd);
      if (timerId !== null) {
        WindowProxy.getInstance().clearTimeout(timerId);
        timerId = null;
      }
      if (this.pendingCompletion_?.epoch === epoch) {
        this.pendingCompletion_ = null;
      }
    };

    const finish = (shouldSendRpc: boolean) => {
      if (settled) {
        return;
      }
      settled = true;
      cleanup();
      resolvePromise?.(shouldSendRpc);
    };

    const onAnimationEnd = (e: AnimationEvent) => {
      if (e.target === this.$.completeButton &&
          e.animationName === 'launchpad-check-pop') {
        finish(true);
      }
    };

    this.pendingCompletion_ = {
      epoch,
      flush: () => {
        if (flushed) {
          return;
        }
        flushed = true;
        finish(false);
        void Promise
            .resolve(launchpadProxyFactory.getInstance()
                         .handler.updateTaskStatus(
                             taskId, TaskStatus.kCompleted))
            .catch(() => {});
      },
    };

    await this.updateComplete;
    if (settled || !this.isConnected || epoch !== this.statusUpdateEpoch_) {
      cleanup();
      return false;
    }

    return new Promise<boolean>(resolve => {
      resolvePromise = resolve;
      this.$.completeButton.addEventListener('animationend', onAnimationEnd);
      timerId = WindowProxy.getInstance().setTimeout(() => {
        timerId = null;
        finish(true);
      }, COMPLETION_ANIMATION_TIMEOUT_MS);
    });
  }

  // Updates this task's status via `LaunchpadPageHandler.updateTaskStatus()`
  // and reports NTP usage. Disables status controls while the IPC is in flight
  // to prevent duplicate mutations from rapid clicks. When completing with
  // animations enabled, waits for the check-pop animation before sending the
  // IPC (flushing immediately on disconnect or task reassignment).
  private async updateTaskStatus_(status: TaskStatus) {
    if (!this.isConnected || !this.task.id ||
        this.isStatusMutationDisabled_()) {
      return;
    }
    const taskId = this.task.id;
    const epoch = ++this.statusUpdateEpoch_;
    this.statusMutationState_ =
        status === TaskStatus.kCompleted ? 'completing' : 'dismissing';
    this.fire('usage');
    if (status === TaskStatus.kCompleted) {
      recordLaunchpadUserAction(LaunchpadUserAction.TASK_COMPLETED);
    } else if (status === TaskStatus.kDismissed) {
      recordLaunchpadUserAction(LaunchpadUserAction.TASK_DISMISSED);
    }
    try {
      if (status === TaskStatus.kCompleted) {
        const shouldSendRpc =
            await this.waitForCompletionAnimation_(taskId, epoch);
        if (!shouldSendRpc) {
          return;
        }
      }
      // TODO(b/585642152): Surface status update failures (`!success` or
      // rejected IPC) via an error banner or toast once UX specifies the error
      // handling.
      const {success} =
          await launchpadProxyFactory.getInstance().handler.updateTaskStatus(
              taskId, status);
      if (epoch === this.statusUpdateEpoch_) {
        this.statusMutationState_ =
            success && status === TaskStatus.kCompleted ? 'completed' : 'idle';
      }
    } catch {
      // Swallow rejected IPC so controls re-enable cleanly; see TODO above.
      if (epoch === this.statusUpdateEpoch_) {
        this.statusMutationState_ = 'idle';
      }
    }
  }

  // Opens the CTA target as a single tab or tab group and reports NTP usage.
  // Disables the CTA button while `openUrlsInTabGroup` is in flight to prevent
  // duplicate tab groups from rapid double-clicks.
  protected async onCtaClick_(e: Event) {
    e.stopPropagation();
    if (this.controlsDisabled || !this.isConnected || !this.openTabAction_ ||
        this.isOpeningTabs_) {
      return;
    }
    recordLaunchpadUserAction(LaunchpadUserAction.TASK_URL_CLICKED);
    switch (this.openTabAction_.kind) {
      case 'url':
        this.fire('usage');
        WindowProxy.getInstance().open(this.openTabAction_.url);
        return;
      case 'view-references':
        await this.openReferenceUrls_(this.openTabAction_.urls);
        return;
      default:
        assertNotReachedCase(this.openTabAction_);
    }
  }

  private async openReferenceUrls_(urls: string[]) {
    if (!this.isConnected || !urls.length || this.isOpeningTabs_) {
      return;
    }
    const epoch = ++this.openTabsEpoch_;
    this.isOpeningTabs_ = true;
    this.fire('usage');
    try {
      if (!this.isConnected || epoch !== this.openTabsEpoch_) {
        return;
      }
      await this.openUrlsInTabGroup_(urls, epoch);
    } finally {
      if (epoch === this.openTabsEpoch_) {
        this.isOpeningTabs_ = false;
      }
    }
  }

  // Invokes agent actuation with the task prompt and reports NTP usage.
  // `runTask` resolves once Glic is invoked (not when the task completes);
  // `isInvokingTask_` disables the button during that IPC hop to prevent
  // duplicate invocations from rapid double-clicks.
  protected async onAgentActuationClick_(e: Event) {
    e.stopPropagation();
    if (this.controlsDisabled || !this.isConnected || !canActOnWeb() ||
        !this.browserTaskPrompt_ || this.isRefreshing || this.isInvokingTask_) {
      return;
    }
    this.isInvokingTask_ = true;
    this.fire('usage');
    recordLaunchpadUserAction(LaunchpadUserAction.AGENT_ACTUATION_TRIGGERED);
    try {
      const {success} =
          await launchpadProxyFactory.getInstance().handler.runTask(
              this.browserTaskPrompt_);
      if (!success) {
        console.error('Failed to run Launchpad task.');
      }
    } catch (err) {
      console.error('Failed to run Launchpad task:', err);
    } finally {
      this.isInvokingTask_ = false;
    }
  }

  // Opens a single URL directly or multiple reference URLs in a tab group named
  // after the task, falling back to individual tabs (capped at
  // `MAX_URLS_TO_OPEN_IN_TAB_GROUP`).
  private async openUrlsInTabGroup_(urls: string[], epoch: number) {
    if (urls.length === 0) {
      return;
    }
    if (urls.length === 1) {
      WindowProxy.getInstance().open(urls[0]!);
      return;
    }
    // TODO(b/585642638): Localize fallback tab group label once UX copy is
    // finalized.
    const groupLabel = this.task.title.trim() || 'Related Tabs';
    try {
      const {success} =
          await launchpadProxyFactory.getInstance().handler.openUrlsInTabGroup(
              groupLabel, urls);
      if (success) {
        return;
      }
    } catch (err) {
      console.error('Failed to open Launchpad tabs in group:', err);
    }

    if (!this.isConnected || epoch !== this.openTabsEpoch_) {
      return;
    }

    // Fallback to opening individual tabs.
    for (const url of urls.slice(0, MAX_URLS_TO_OPEN_IN_TAB_GROUP)) {
      WindowProxy.getInstance().open(url);
    }
  }

  // Parses the task's primary structured action (`task.actions[0]`) into the
  // CTA pill action (`openTabAction_`) and optional agent actuation prompt
  // (`browserTaskPrompt_`). Only valid HTTP(S) targets are accepted:
  // - `humanAction`: opens `targetUrl` in a new tab via the CTA pill.
  // - `viewReferencesAction`: filters and deduplicates HTTP(S) reference URLs;
  //   a single URL opens directly as a normal tab, while multiple URLs open in
  //   a tab group.
  // - `browserTaskAction`: requires both an HTTP(S) URL and a non-empty
  //   prompt; opens `targetUrl` via the CTA pill and, when `canActOnWeb()` is
  //   true, also enables the agent actuation button.
  // Invalid or missing actions clear both fields so `#taskActions` is hidden.
  private updateActions_() {
    let openTabAction: OpenTabAction|null = null;
    let browserTaskPrompt = '';

    // The server emits at most one action per task, so only inspect the first
    // entry.
    // TODO(b/585642638): Localize fallback CTA button labels once UX copy is
    // finalized.
    const action = this.task?.actions?.[0];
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
        if (urls.length === 1) {
          openTabAction = {
            kind: 'url',
            label: label || 'Open tab',
            url: urls[0]!,
          };
        } else if (urls.length > 1) {
          openTabAction = {
            kind: 'view-references',
            label: label || 'Open tabs',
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
          if (canActOnWeb() || this.controlsDisabled) {
            browserTaskPrompt = prompt;
          }
        }
      }
    }

    this.openTabAction_ = openTabAction;
    this.browserTaskPrompt_ = browserTaskPrompt;
    this.sourceUrls_ = extractReferenceUrls(this.task?.sourceReferences ?? []);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-launchpad-task-item': LaunchpadTaskItemElement;
  }
}

customElements.define(LaunchpadTaskItemElement.is, LaunchpadTaskItemElement);
