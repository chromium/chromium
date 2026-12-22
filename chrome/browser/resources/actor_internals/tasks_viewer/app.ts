// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_icon/cr_icon.js';
import '//resources/cr_elements/cr_toolbar/cr_toolbar_search_field.js';
import '//resources/cr_elements/icons.html.js';
import './icons.html.js';
import './task_card.js';
import './task_detail.js';

import type {CrToolbarSearchFieldElement} from '//resources/cr_elements/cr_toolbar/cr_toolbar_search_field.js';
import {assert} from '//resources/js/assert.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from '//resources/lit/v3_0/lit.rollup.js';

import {browserProxyFactory} from './actor_task.mojom-webui.js';
import type {Task, TaskListClientCallbackRouter} from './actor_task.mojom-webui.js';
import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import type {ActorTaskCardElement} from './task_card.js';
import type {ActorTaskDetailElement} from './task_detail.js';
import {LIFECYCLE_META, matchesTaskSearch} from './task_utils.js';

type TaskTab = 'now'|'history';

export interface ActorTaskViewerAppElement {
  $: {
    search: CrToolbarSearchFieldElement,
  };
}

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
      activeTab_: {type: String},
      filteredTasks_: {type: Array},
      historyCount_: {type: Number},
      loading_: {type: Boolean},
      nowCount_: {type: Number},
      searchQuery_: {type: String},
      selectedTaskId_: {type: Number},
      selectedTask_: {type: Object},
      tasks_: {type: Array},
    };
  }

  protected accessor filteredTasks_: Task[] = [];
  protected accessor historyCount_: number = 0;
  protected accessor loading_: boolean = true;
  protected accessor nowCount_: number = 0;
  protected accessor selectedTask_: Task|null = null;
  private accessor activeTab_: TaskTab = 'now';
  private accessor searchQuery_: string = '';
  private accessor selectedTaskId_: number|null = null;
  private accessor tasks_: Task[] = [];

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

  override willUpdate(changedProperties: PropertyValues<this>) {
    super.willUpdate(changedProperties);
    const changed = changedProperties as Map<PropertyKey, unknown>;

    if (changed.has('tasks_')) {
      let nowCount = 0;
      for (const task of this.tasks_) {
        if (LIFECYCLE_META[task.lifecycle].active) {
          nowCount++;
        }
      }
      this.nowCount_ = nowCount;
      this.historyCount_ = this.tasks_.length - nowCount;
    }

    if (changed.has('tasks_') || changed.has('selectedTaskId_')) {
      this.selectedTask_ = this.selectedTaskId_ === null ?
          null :
          (this.tasks_.find(item => item.id === this.selectedTaskId_) ?? null);
      if (!this.selectedTask_) {
        this.selectedTaskId_ = null;
      }
    }

    if (!this.selectedTask_ &&
        (changed.has('tasks_') || changed.has('activeTab_') ||
         changed.has('searchQuery_') || changed.has('selectedTaskId_'))) {
      this.filteredTasks_ = this.computeFilteredTasks_();
    }
  }

  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    const changed = changedProperties as Map<PropertyKey, unknown>;
    if (!changed.has('selectedTask_')) {
      return;
    }
    const prev = changed.get('selectedTask_') as Task | null | undefined;
    if (this.selectedTask_ && !prev) {
      void this.focusDetail_(this.selectedTask_.id);
      return;
    }
    if (!this.selectedTask_ && prev) {
      void this.restoreListFocus_(prev.id);
    }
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
    const next = this.tasks_.filter(item => item.id !== id);
    if (next.length !== this.tasks_.length) {
      this.tasks_ = next;
    }
  }

  private computeFilteredTasks_(): Task[] {
    const query = this.searchQuery_.trim().toLowerCase();
    if (query) {
      return this.tasks_.filter(task => matchesTaskSearch(task, query));
    }
    const showActive = this.activeTab_ === 'now';
    return this.tasks_.filter(
        task => LIFECYCLE_META[task.lifecycle].active === showActive);
  }

  private async focusDetail_(taskId: number) {
    const detail = this.shadowRoot.querySelector<ActorTaskDetailElement>(
        'actor-task-detail');
    assert(detail);
    await detail.updateComplete;
    if (!this.isConnected || !detail.isConnected ||
        this.selectedTask_?.id !== taskId) {
      return;
    }
    detail.focusBackButton();
  }

  private async restoreListFocus_(prevTaskId: number) {
    if (this.shadowRoot.activeElement) {
      return;
    }
    const opener = this.shadowRoot.querySelector<ActorTaskCardElement>(
        `actor-task-card[data-task-id="${prevTaskId}"]`);
    if (opener) {
      await opener.updateComplete;
      if (!this.isConnected || this.selectedTask_ ||
          this.shadowRoot.activeElement) {
        return;
      }
      if (opener.isConnected) {
        opener.focusOpenButton();
        return;
      }
    }
    const heading =
        this.shadowRoot.querySelector<HTMLElement>('#sectionHeading');
    assert(heading);
    heading.focus();
  }

  private isSearching_(): boolean {
    return this.searchQuery_.trim().length > 0;
  }

  protected isTabActive_(tab: TaskTab): boolean {
    return !this.isSearching_() && !this.selectedTask_ &&
        this.activeTab_ === tab;
  }

  protected getSectionHeading_(): string {
    if (this.isSearching_()) {
      return `Search results (${this.filteredTasks_.length})`;
    }
    return this.activeTab_ === 'now' ? 'Running now' : 'History';
  }

  protected getEmptyMessage_(): string {
    if (this.tasks_.length === 0) {
      return 'No actor tasks.';
    }
    if (this.isSearching_()) {
      return 'No matching tasks.';
    }
    return this.activeTab_ === 'now' ? 'No running tasks.' :
                                       'No finished tasks.';
  }

  protected onNavClick_(e: Event) {
    const target = e.currentTarget as HTMLElement;
    // Move focus explicitly so closing the detail view keeps focus on the
    // clicked tab.
    target.focus();
    const tab = target.dataset['tab'];
    assert(tab === 'now' || tab === 'history');
    this.activeTab_ = tab;
    this.searchQuery_ = '';
    this.$.search.setValue('', /*noEvent=*/ true);
    this.selectedTaskId_ = null;
  }

  protected onSearchChanged_(e: CustomEvent<string>) {
    if (this.searchQuery_ === e.detail) {
      return;
    }
    this.searchQuery_ = e.detail;
    this.selectedTaskId_ = null;
  }

  protected onTaskSelect_(e: CustomEvent<number>) {
    this.selectedTaskId_ = e.detail;
  }

  protected onOpenTabClick_(e: CustomEvent<number>) {
    browserProxyFactory.getInstance().handler.focusTab(e.detail);
  }

  protected onDetailBackClick_() {
    this.selectedTaskId_ = null;
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'actor-task-viewer-app': ActorTaskViewerAppElement;
  }
}

customElements.define(ActorTaskViewerAppElement.is, ActorTaskViewerAppElement);
