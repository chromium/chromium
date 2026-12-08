// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_action_menu/cr_action_menu.js';
import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_collapse/cr_collapse.js';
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

import {browserProxyFactory} from '../context_hub.mojom-webui.js';
import {browserProxyFactory as launchpadBrowserProxyFactory, MAX_URLS_TO_OPEN_IN_TAB_GROUP} from '../launchpad.mojom-webui.js';
import {TaskStatus} from '../launchpad_types.mojom-webui.js';
import type {LaunchpadAction, SourceReference} from '../launchpad_types.mojom-webui.js';

import {getCss} from './todo_item.css.js';
import {getHtml} from './todo_item.html.js';

const FIRST_PARTY_FORM_URL =
    'https://docs.google.com/forms/d/e/1FAIpQLSdKC1R7AWz6L0rRlCsCkF9cT7Q4KqGCU8mfT2qNFyWscUVo8g/viewform';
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

interface SourceReferenceItem {
  label: string;
  url: string;
}

function areReferencesEqual(
    a: SourceReferenceItem[], b: SourceReferenceItem[]): boolean {
  if (a.length !== b.length) {
    return false;
  }
  for (let i = 0; i < a.length; i++) {
    if (a[i]!.url !== b[i]!.url || a[i]!.label !== b[i]!.label) {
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
      id: {type: String},
      heading: {type: String},
      description: {type: String},
      status: {type: Number},
      actions: {type: Array},
      sourceReferences: {type: Array},
      score: {type: Number},
      liked: {type: Boolean},
      feedbackMode: {type: Boolean},
      disable_state_mgmt: {type: Boolean},
      disableRunTask: {type: Boolean},
      disable_feedback: {type: Boolean},
      isRunningTask_: {type: Boolean},
      isUpdatingStatus_: {type: Boolean},
      isReferencesExpanded_: {type: Boolean},
      references_: {type: Array},
      openTabAction_: {type: Object},
      browserTaskAction_: {type: Object},
    };
  }

  override accessor id: string = '';
  accessor heading: string = '';
  accessor description: string = '';
  accessor status: TaskStatus = TaskStatus.kActive;
  accessor actions: LaunchpadAction[] = [];
  accessor sourceReferences: SourceReference[] = [];
  accessor score: number|null|undefined = null;
  accessor liked: boolean|null = null;
  accessor feedbackMode: boolean = false;
  accessor disable_state_mgmt: boolean = false;
  accessor disableRunTask: boolean = false;
  // TODO(b/586300169): Support thumbs up/down feedback for Launchpad tasks.
  accessor disable_feedback: boolean = false;
  protected accessor isRunningTask_: boolean = false;
  protected accessor isUpdatingStatus_: boolean = false;
  protected accessor isReferencesExpanded_: boolean = false;
  protected accessor references_: SourceReferenceItem[] = [];
  protected accessor openTabAction_: OpenTabAction|null = null;
  protected accessor browserTaskAction_: BrowserTaskActionItem|null = null;

  private readonly launchpadEnabled_: boolean =
      loadTimeData.valueExists('kLaunchpad') &&
      loadTimeData.getBoolean('kLaunchpad');
  private readonly canActOnWeb_: boolean = this.launchpadEnabled_ &&
      loadTimeData.valueExists('can_act_on_web') &&
      loadTimeData.getBoolean('can_act_on_web');

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);

    let referencesChanged = false;
    if (changedProperties.has('sourceReferences')) {
      const nextReferences = this.computeReferences_();
      referencesChanged =
          !areReferencesEqual(this.references_, nextReferences);
      if (referencesChanged) {
        this.references_ = nextReferences;
      }
    }
    if (changedProperties.has('id') || referencesChanged) {
      this.isReferencesExpanded_ = false;
    }
    if (changedProperties.has('actions')) {
      this.updateActions_();
    }
  }

  protected getCheckCircleIcon_(): string {
    return this.status === TaskStatus.kCompleted ?
        'cr:check-circle' :
        'context-hub:radio-button-unchecked';
  }

  protected getThumbsUpIcon_(): string {
    return this.liked === true ? 'cr:thumb-up-filled' : 'cr:thumb-up';
  }

  protected getThumbsDownIcon_(): string {
    return this.liked === false ? 'cr:thumb-down-filled' : 'cr:thumb-down';
  }

  protected async onThumbsUpClick_(e: Event) {
    await this.onThumbClick_(e, true);
  }

  protected async onThumbsDownClick_(e: Event) {
    await this.onThumbClick_(e, false);
  }

  // TODO(crbug.com/587591147): Add Launchpad support. Currently unreachable.
  private async onThumbClick_(e: Event, like: boolean) {
    e.stopPropagation();
    if (this.disable_feedback) {
      return;
    }
    // If the thumb is already clicked, unselect it.
    if (this.liked === like) {
      this.liked = null;
      try {
        await browserProxyFactory.getInstance().handler.deleteTodoFeedback(
            this.id);
      } catch (err) {
        console.error('Failed to delete todo feedback:', err);
      }
      this.fire('feedback-changed', {todoId: this.id, liked: null});
      return;
    }

    this.liked = like;
    try {
      await browserProxyFactory.getInstance().handler.setTodoFeedback({
        todoId: this.id,
        liked: like,
      });
    } catch (err) {
      console.error('Failed to set todo feedback:', err);
    }
    this.fire('feedback-changed', {todoId: this.id, liked: like});

    const scoreStr = this.score !== null && this.score !== undefined ?
        this.score.toFixed(2) :
        '';
    const actionUrl =
        this.openTabAction_?.kind === 'url' ? this.openTabAction_.url : '';
    const details = [
      this.heading,
      this.description,
      actionUrl,
      scoreStr,
    ].join(' / ');

    const params = new URLSearchParams({
      'usp': 'pp_url',
      [ENTRY_LIKED]: like ? 'Liked' : 'Disliked',
      [ENTRY_DETAILS]: details,
    });
    window.open(`${FIRST_PARTY_FORM_URL}?${params.toString()}`, '_blank');
  }

  protected async onCheckCircleClick_(e: Event) {
    e.stopPropagation();
    const nextStatus = this.status === TaskStatus.kCompleted ?
        TaskStatus.kActive :
        TaskStatus.kCompleted;
    await this.updateTaskStatus_(nextStatus);
  }

  protected async onDismissButtonClick_(e: Event) {
    e.stopPropagation();
    this.$.menu.close();
    await this.updateTaskStatus_(TaskStatus.kDismissed);
  }

  protected async onMenuMarkActiveButtonClick_(e: Event) {
    e.stopPropagation();
    this.$.menu.close();
    await this.updateTaskStatus_(TaskStatus.kActive);
  }

  protected onMoreButtonClick_(e: Event) {
    e.stopPropagation();
    if (this.disable_state_mgmt || this.isUpdatingStatus_) {
      return;
    }
    this.$.menu.showAt(e.currentTarget as HTMLElement);
  }

  protected onReferencesToggleClick_(e: Event) {
    e.stopPropagation();
    this.isReferencesExpanded_ = !this.isReferencesExpanded_;
  }

  private async updateTaskStatus_(status: TaskStatus) {
    if (!this.launchpadEnabled_ || !this.id || this.disable_state_mgmt ||
        this.isUpdatingStatus_) {
      return;
    }
    this.isUpdatingStatus_ = true;
    try {
      const {success} = await launchpadBrowserProxyFactory.getInstance()
                            .handler.updateTaskStatus(this.id, status);
      if (!success) {
        console.error('Failed to update task status.');
      }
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
      const groupLabel = this.heading || 'Related Tabs';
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
    for (const url of urls.slice(0, MAX_URLS_TO_OPEN_IN_TAB_GROUP)) {
      OpenWindowProxyImpl.getInstance().openUrl(url);
    }
  }

  private updateActions_() {
    let openTabAction: OpenTabAction|null = null;
    let browserTaskAction: BrowserTaskActionItem|null = null;

    // The server emits at most one action per task, so only inspect the first
    // entry.
    const action = this.actions?.[0];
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

  private computeReferences_(): SourceReferenceItem[] {
    if (!this.sourceReferences) {
      return [];
    }
    const references: SourceReferenceItem[] = [];
    for (const item of this.sourceReferences) {
      let label = '';
      let url = '';
      if (item.gmail) {
        url = item.gmail.messageUrl;
        label = item.gmail.subject.trim() || 'Gmail';
      } else if (item.chromeHistoryEntry) {
        url = item.chromeHistoryEntry.url;
        label = item.chromeHistoryEntry.title.trim() || url;
      }
      if (isWebUrl(url)) {
        references.push({label, url});
      }
    }
    return references;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'todo-item': TodoItemElement;
  }
}

customElements.define(TodoItemElement.is, TodoItemElement);
