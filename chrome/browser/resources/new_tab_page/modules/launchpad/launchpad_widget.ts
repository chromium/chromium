// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/cr_button/cr_button.js';
import 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import 'chrome://resources/cr_elements/icons.html.js';
import '../icons.html.js';
import '../module_header.js';
import './icons.html.js';
import './launchpad_task_list.js';

import {getInstance as getAnnouncerInstance} from 'chrome://resources/cr_elements/cr_a11y_announcer/cr_a11y_announcer.js';
import type {CrButtonElement} from 'chrome://resources/cr_elements/cr_button/cr_button.js';
import type {CrIconButtonElement} from 'chrome://resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {Time} from 'chrome://resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import {I18nMixinLit, loadTimeData} from '../../i18n_setup.js';
import {browserProxyFactory as launchpadProxyFactory} from '../../launchpad.mojom-webui.js';
import {TaskStatus} from '../../launchpad_types.mojom-webui.js';
import type {LaunchpadTask, TasksGenerationMetadata} from '../../launchpad_types.mojom-webui.js';
import {WindowProxy} from '../../window_proxy.js';
import {ModuleDescriptor} from '../module_descriptor.js';
import type {MenuItem, ModuleHeaderElement} from '../module_header.js';

import {LaunchpadUserAction, recordLaunchpadUserAction} from './launchpad_metrics.js';
import type {LaunchpadTaskListElement} from './launchpad_task_list.js';
import {getValidatedLaunchpadHttpsUrl} from './launchpad_utils.js';
import {getCss} from './launchpad_widget.css.js';
import {getHtml} from './launchpad_widget.html.js';

const MAX_VISIBLE_TASKS = 3;
// Delay before showing the initial-load shimmer card while `getTasks()` is in
// flight, avoiding a shimmer flash on fast warm-cache hits while still giving
// loading feedback on slow cold server misses.
const INITIAL_LOAD_SHIMMER_DELAY_MS = 400;
const RELATIVE_TIME_UPDATE_INTERVAL_MS = 60_000;
const LAUNCHPAD_FULL_PAGE_URL = 'chrome://context-hub/#launchpad';

// Sample tasks displayed with disabled controls when the user clicks
// "See sample to-dos".
// TODO(b/585642638): Localize sample task strings once UX copy is finalized.
const SAMPLE_TASKS: LaunchpadTask[] = [
  {
    id: 'sample-1',
    title: 'RSVP to dinner',
    description: 'Jamie’s birthday dinner at Nopa, reply by Thursday',
    status: TaskStatus.kActive,
    score: 0.9,
    sourceReferences: [],
    actions: [{
      label: 'RSVP',
      payload: {
        browserTaskAction: {
          targetUrl: 'https://www.google.com/',
          actionPrompt: 'RSVP to dinner',
        },
      },
    }],
    deadlineLabel: 'Sat at 7pm',
  },
  {
    id: 'sample-2',
    title: 'Pay electricity bill',
    description: 'PG&E statement for $86.42, autopay is off',
    status: TaskStatus.kActive,
    score: 0.8,
    sourceReferences: [],
    actions: [{
      label: 'Pay bill',
      payload: {humanAction: {targetUrl: 'https://www.google.com/'}},
    }],
    deadlineLabel: 'Due Friday',
  },
  {
    id: 'sample-3',
    title: 'Return your order',
    description: 'Wool sweater from Everlane, free returns end soon',
    status: TaskStatus.kActive,
    score: 0.7,
    sourceReferences: [],
    actions: [{
      label: 'Start return',
      payload: {humanAction: {targetUrl: 'https://www.google.com/'}},
    }],
    deadlineLabel: '5 days left',
  },
];
// Converts a Mojo `Time` (microseconds since the Windows epoch)
// to a JS `Date`, returning `null` for unset or out-of-range values.
// TODO(b/585642152): Move to a shared location so Context Hub and NTP can
// reuse this helper.
function convertMojoTimeToDate(mojoTime: Time|null): Date|null {
  if (!mojoTime || mojoTime.internalValue <= 0n) {
    return null;
  }
  const unixEpochUs = mojoTime.internalValue - 11644473600000000n;
  const date = new Date(Number(unixEpochUs / 1000n));
  return Number.isNaN(date.getTime()) ? null : date;
}

// Orders tasks by descending importance score, breaking ties alphabetically
// by title.
// TODO(b/585642152): Move to a shared location so Context Hub and NTP can
// reuse this helper.
function compareTasks(a: LaunchpadTask, b: LaunchpadTask): number {
  return b.score - a.score || a.title.localeCompare(b.title);
}

// Filters to active tasks sorted for display.
function getActiveTasks(tasks: LaunchpadTask[]): LaunchpadTask[] {
  return tasks.filter(task => task.status === TaskStatus.kActive)
      .sort(compareTasks);
}

// Formats `date` as a compact relative age string (e.g., "just now", "5m ago"),
// clamping future clock skew to 0.
// TODO(b/585642638): Localize relative timestamp strings once UX copy is
// finalized.
// TODO(b/585642152): Move to a shared location so Context Hub and NTP can
// reuse this helper.
function formatRelativeAge(date: Date, nowMs: number): string {
  const diffMs = Math.max(0, nowMs - date.getTime());
  const diffMin = Math.floor(diffMs / 60000);
  if (diffMin < 1) {
    return 'just now';
  }
  const diffHours = Math.floor(diffMin / 60);
  if (diffHours < 1) {
    return `${diffMin}m ago`;
  }
  const diffDays = Math.floor(diffHours / 24);
  if (diffDays < 1) {
    return `${diffHours}h ago`;
  }
  return `${diffDays}d ago`;
}

export interface LaunchpadWidgetElement {
  $: {
    emptyStateActions: HTMLElement,
    emptyStateCard: HTMLElement,
    emptyStateDescription: HTMLElement,
    emptyStateSeeMoreButton: CrButtonElement,
    emptyStateTitle: HTMLElement,
    errorStateCard: HTMLElement,
    errorStateRefreshButton: CrButtonElement,
    errorStatus: HTMLElement,
    feedbackLink: HTMLAnchorElement,
    generatingCard: HTMLElement,
    generatingTitle: HTMLElement,
    greeting: HTMLElement,
    greetingRow: HTMLElement,
    headerActions: HTMLElement,
    moduleHeader: ModuleHeaderElement,
    previewBadge: HTMLElement,
    refreshButton: CrIconButtonElement,
    refreshSpinner: HTMLElement,
    refreshingStatus: HTMLElement,
    refreshingText: HTMLElement,
    sampleBackLink: HTMLButtonElement,
    seeMore: HTMLElement,
    seeMoreLink: HTMLAnchorElement,
    seeSampleTodosLink: HTMLButtonElement,
    taskList: LaunchpadTaskListElement,
    updatedText: HTMLElement,
  };
}

const LaunchpadWidgetElementBase = I18nMixinLit(CrLitElement);

/**
 * The Launchpad widget, which helps users stay on top of their tasks on the
 * New Tab Page.
 */
export class LaunchpadWidgetElement extends LaunchpadWidgetElementBase {
  static get is() {
    return 'ntp-launchpad-widget';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      hasError_: {type: Boolean},
      isAwaitingInitialLoad_: {type: Boolean},
      isRefreshing_: {type: Boolean},
      isRunningInitialGeneration_: {type: Boolean},
      lastUpdatedAge_: {type: String},
      showSampleTasks_: {type: Boolean},
      totalActiveTaskCount_: {type: Number},
      visibleTasks_: {type: Array},
    };
  }

  private accessor hasError_: boolean = false;
  private accessor isAwaitingInitialLoad_: boolean = false;
  // In-place refresh shows a compact header spinner while keeping the current
  // greeting and task list or empty state visible.
  protected accessor isRefreshing_: boolean = false;
  // Initial or cold-cache generation replaces the header actions, greeting,
  // and body with the full-card shimmer state.
  protected accessor isRunningInitialGeneration_: boolean = false;
  protected accessor lastUpdatedAge_: string = '';
  private accessor showSampleTasks_: boolean = false;
  private accessor totalActiveTaskCount_: number = 0;
  private accessor visibleTasks_: LaunchpadTask[] = [];
  protected readonly feedbackFormUrl_: string =
      getValidatedLaunchpadHttpsUrl('launchpadFeedbackUrl');
  protected readonly fullPageUrl_: string = LAUNCHPAD_FULL_PAGE_URL;
  protected readonly userName_: string =
      (loadTimeData.valueExists('userGivenName') ?
           loadTimeData.getString('userGivenName') :
           '')
          .trim();

  private listenerIds_: number[] = [];
  private initialLoadTimerId_: number|null = null;
  private relativeTimeTimerId_: number|null = null;
  private lastGenerationTime_: Date|null = null;
  private hasLoadedTasks_: boolean = false;
  private showInitialLoadShimmer_: boolean = false;
  // Guards against stale `getTasks()` task lists when a newer `onTasksChanged`
  // notification or reconnect supersedes it.
  private loadEpoch_: number = 0;
  // Guards against stale `generateTasks()` replies across observer completion,
  // newer clicks, and disconnect/reconnect.
  private generateEpoch_: number = 0;
  // Guards against stale `getTasks()` generation metadata when an observer
  // event or local `generateTasks()` starts before `getTasks()` resolves.
  private generationStateEpoch_: number = 0;
  // Tracks whether task generation is idle, awaiting the observer start of a
  // local `generateTasks()` RPC (`'local-pending'`), running a local cycle
  // confirmed by the observer (`'local-started'`), or running a remote cycle
  // (`'remote'`).
  private generationState_: 'idle'|'local-pending'|'local-started'|'remote' =
      'idle';
  // Underlying generation/update error state before visibility suppression.
  private hasGenerationError_: boolean = false;
  // Latches the presentation mode ('initial' shimmer vs. 'refresh' spinner)
  // once initial task loading completes so receiving `onTasksChanged` shortly
  // before `onTasksGenerationStateChanged(false)` does not flash modes or emit
  // a duplicate announcement.
  private activeGenerationMode_: 'none'|'initial'|'refresh' = 'none';
  // Tracks which refresh button had focus when activated so focus can be
  // restored after the button is re-enabled/shown, unless the user focused
  // another element while generation was in progress.
  private restoreRefreshTarget_: 'header'|'error-card'|null = null;
  // Invalidates pending sample-mode `updateComplete` focus callbacks across
  // disconnects, refreshes, and rapid mode switches.
  private sampleFocusEpoch_: number = 0;

  // Subscribes to live task and generation state push updates, resumes the
  // relative-timestamp timer if needed, and triggers the initial `getTasks()`
  // fetch.
  override connectedCallback() {
    super.connectedCallback();
    // Suppress the entry animation when reconnecting an already-loaded widget
    // (e.g. when moved in the NTP grid) so CSS animations do not replay and
    // flash the card.
    if (this.hasLoadedTasks_) {
      this.toggleAttribute('suppress-entry-animation', true);
    }
    const {callbackRouter} = launchpadProxyFactory.getInstance();
    this.listenerIds_.push(
        callbackRouter.onTasksChanged.addListener((tasks: LaunchpadTask[]) => {
          this.loadEpoch_++;
          this.finishInitialLoad_();
          this.updateTasks_(tasks);
          this.syncGenerationState_();
        }));
    this.listenerIds_.push(
        callbackRouter.onTasksGenerationStateChanged.addListener(
            (metadata: TasksGenerationMetadata) => {
              this.generationStateEpoch_++;
              this.applyMetadata_(metadata);
            }));
    this.updateLastUpdatedText_();
    this.scheduleRelativeTimeTimer_();
    this.fetchTasks_();
  }

  // Invalidates in-flight RPCs, cancels pending timers, resets transient
  // loading state, and unregisters Mojo callback listeners.
  override disconnectedCallback() {
    super.disconnectedCallback();
    this.loadEpoch_++;
    this.generateEpoch_++;
    this.generationStateEpoch_++;
    this.sampleFocusEpoch_++;
    this.finishInitialLoad_();
    this.clearRelativeTimeTimer_();
    this.generationState_ = 'idle';
    this.hasGenerationError_ = false;
    this.restoreRefreshTarget_ = null;
    this.showSampleTasks_ = false;
    this.syncGenerationState_();
    if (this.listenerIds_.length > 0) {
      const {callbackRouter} = launchpadProxyFactory.getInstance();
      this.listenerIds_.forEach(id => callbackRouter.removeListener(id));
      this.listenerIds_ = [];
    }
  }

  // Announces initial-generation, in-place refresh, and error transitions to
  // screen readers, and restores keyboard focus to `#refreshButton` or
  // `#errorStateRefreshButton` once a user-initiated refresh finishes if focus
  // was dropped to `document.body`.
  override updated(changedProperties: PropertyValues<this>) {
    super.updated(changedProperties);
    if (!this.isConnected) {
      return;
    }
    const changedPrivateProperties =
        changedProperties as Map<PropertyKey, unknown>;
    // TODO(b/585642638): Localize status announcements once UX copy is
    // finalized.
    if (changedPrivateProperties.has('isRunningInitialGeneration_') &&
        this.isRunningInitialGeneration_) {
      getAnnouncerInstance().announce('Finding your to-dos…');
    } else if (
        changedPrivateProperties.has('isRefreshing_') && this.isRefreshing_ &&
        !this.isRunningInitialGeneration_) {
      getAnnouncerInstance().announce('Refreshing to-dos');
    } else if (
        (changedPrivateProperties.has('hasError_') ||
         (changedPrivateProperties.has('isRefreshing_') &&
          !this.isRefreshing_ && !this.isRunningInitialGeneration_)) &&
        this.hasError_) {
      getAnnouncerInstance().announce('Failed to update to-dos');
    }

    if (this.restoreRefreshTarget_ && !this.isGenerating_() &&
        !this.isBodyHidden_()) {
      const target = this.restoreRefreshTarget_;
      this.restoreRefreshTarget_ = null;
      if (!document.activeElement || document.activeElement === document.body) {
        const button = target === 'error-card' && this.hasError_ &&
                this.getDisplayedTasks_().length === 0 ?
            this.$.errorStateRefreshButton :
            this.$.refreshButton;
        button.focus({preventScroll: true});
      }
    }
  }

  // Hides header actions during the initial 400ms wait before body content or
  // the generating skeleton is shown.
  protected isHeaderActionsHidden_(): boolean {
    return this.isAwaitingInitialLoad_ && !this.isRunningInitialGeneration_;
  }

  // Hides greeting, empty state, and task list while initial loading is
  // pending or the full-card shimmer is active.
  protected isBodyHidden_(): boolean {
    return this.isAwaitingInitialLoad_ || this.isRunningInitialGeneration_;
  }

  protected isShowingSampleTasks_(): boolean {
    return !this.isBodyHidden_() && this.visibleTasks_.length === 0 &&
        this.showSampleTasks_;
  }

  protected isErrorStatusHidden_(): boolean {
    return !this.hasError_ || this.getDisplayedTasks_().length === 0 ||
        this.isShowingSampleTasks_();
  }

  protected isEmptyStateHidden_(): boolean {
    return this.isBodyHidden_() || this.getDisplayedTasks_().length > 0 ||
        this.hasError_;
  }

  protected isErrorStateHidden_(): boolean {
    return this.isBodyHidden_() || this.getDisplayedTasks_().length > 0 ||
        !this.hasError_;
  }

  protected isSeeMoreHidden_(): boolean {
    return this.isBodyHidden_() &&
        !(this.isRunningInitialGeneration_ && Boolean(this.feedbackFormUrl_));
  }

  protected isSeeMoreLinkHidden_(): boolean {
    return this.isRunningInitialGeneration_ ||
        (this.getDisplayedTasks_().length === 0 &&
         this.isEmptyStateHidden_()) ||
        this.isShowingSampleTasks_();
  }

  protected isSeeSampleTodosLinkHidden_(): boolean {
    return this.getDisplayedTasks_().length > 0 || !this.hasError_;
  }

  protected getDisplayedTasks_(): LaunchpadTask[] {
    return this.isShowingSampleTasks_() ? SAMPLE_TASKS : this.visibleTasks_;
  }

  protected getSeeMoreLinkText_(): string {
    return this.getDisplayedTasks_().length === 0 ? 'Open full page' :
                                                    'See all';
  }

  protected getSeeMoreLinkAriaLabel_(): string {
    return this.getDisplayedTasks_().length === 0 ?
        'Open full page for Chrome Launchpad to-dos' :
        'See all Chrome Launchpad to-dos';
  }

  protected getErrorStatusText_(): string {
    return this.lastUpdatedAge_ ? `Couldn’t refresh · ${this.lastUpdatedAge_}` :
                                  'Couldn’t refresh';
  }

  protected getUpdatedText_(): string {
    return this.lastUpdatedAge_ ? `Updated ${this.lastUpdatedAge_}` : '';
  }

  protected getMenuItems_(): MenuItem[] {
    return [
      {
        action: 'disable',
        icon: loadTimeData.getBoolean('webuiRoundedIconsEnabled') ?
            'modules:block' :
            'modules:block-old',
        text: this.i18nRecursive(
            '', 'modulesDisableButtonTextV2', 'modulesLaunchpadTitle'),
      },
    ];
  }

  private isCappedTaskList_(): boolean {
    return this.totalActiveTaskCount_ > MAX_VISIBLE_TASKS;
  }

  protected getGreetingPrefix_(): string {
    return this.isCappedTaskList_() ? 'Here are' : 'You have';
  }

  // TODO(b/585642638): Localize to-do count string via PluralStringProxy once
  // UX copy is finalized.
  protected getTodoCountText_(): string {
    if (this.isCappedTaskList_()) {
      return `${MAX_VISIBLE_TASKS} of ${this.totalActiveTaskCount_} to-dos`;
    }
    return this.totalActiveTaskCount_ === 1 ?
        '1 to-do' :
        `${this.totalActiveTaskCount_} to-dos`;
  }

  protected onDisableButtonClick_() {
    this.fire('disable-module', {
      message: this.i18n(
          'disableModuleToastMessage', this.i18n('modulesLaunchpadTitle')),
    });
  }

  protected onFeedbackLinkClick_() {
    this.fire('usage');
  }

  protected onSeeMoreLinkClick_() {
    this.fire('usage');
    recordLaunchpadUserAction(LaunchpadUserAction.SHOW_MORE_CLICKED);
  }

  protected onSampleBackClick_() {
    this.fire('usage');
    this.showSampleTasks_ = false;
    const epoch = ++this.sampleFocusEpoch_;
    void this.updateComplete.then(() => {
      if (this.isConnected && epoch === this.sampleFocusEpoch_ &&
          !this.isBodyHidden_() && !this.isGenerating_() &&
          this.getDisplayedTasks_().length === 0 && this.hasError_) {
        this.$.seeSampleTodosLink.focus({preventScroll: true});
      }
    });
  }

  protected onShowSampleTodosClick_() {
    this.fire('usage');
    this.showSampleTasks_ = true;
    // TODO(b/585642638): Localize status announcement once UX copy is
    // finalized.
    getAnnouncerInstance().announce('Showing sample to-dos');
    const epoch = ++this.sampleFocusEpoch_;
    void this.updateComplete.then(() => {
      if (this.isConnected && epoch === this.sampleFocusEpoch_ &&
          !this.isBodyHidden_() && this.isShowingSampleTasks_()) {
        this.$.sampleBackLink.focus({preventScroll: true});
      }
    });
  }

  protected onEmptyStateSeeMoreClick_() {
    this.onSeeMoreLinkClick_();
    WindowProxy.getInstance().open(this.fullPageUrl_);
  }

  // Fires `usage` and triggers a manual task refresh, ignoring clicks while a
  // generation cycle is already in progress and tracking `generateEpoch_` /
  // `generationState_` so late RPC replies do not overwrite observer-completed
  // or newer remote generation cycles.
  protected async onRefreshButtonClick_() {
    if (!this.isConnected || this.isGenerating_()) {
      return;
    }
    if (this.shadowRoot.activeElement === this.$.refreshButton) {
      this.restoreRefreshTarget_ = 'header';
    } else if (
        this.shadowRoot.activeElement === this.$.errorStateRefreshButton) {
      this.restoreRefreshTarget_ = 'error-card';
    } else {
      this.restoreRefreshTarget_ = null;
    }
    const generateEpoch = ++this.generateEpoch_;
    this.sampleFocusEpoch_++;
    this.finishInitialLoad_();
    this.showSampleTasks_ = false;
    this.generationState_ = 'local-pending';
    this.generationStateEpoch_++;
    this.syncGenerationState_();
    this.fire('usage');
    recordLaunchpadUserAction(LaunchpadUserAction.REFRESH_CLICKED);
    if (!this.isConnected || generateEpoch !== this.generateEpoch_) {
      return;
    }
    let hasError = false;
    try {
      const {success} =
          await launchpadProxyFactory.getInstance().handler.generateTasks();
      hasError = !success;
    } catch {
      hasError = true;
    }
    if (!this.isConnected || generateEpoch !== this.generateEpoch_) {
      return;
    }
    this.finishGenerateTasks_(hasError);
  }

  // Returns whether either a remote generation or local `generateTasks()`
  // request is currently active.
  private isGenerating_(): boolean {
    return this.generationState_ !== 'idle';
  }

  // Cancels any pending initial-load shimmer delay timer.
  private clearInitialLoadTimer_() {
    if (this.initialLoadTimerId_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.initialLoadTimerId_);
      this.initialLoadTimerId_ = null;
    }
  }

  // Ends the initial-load wait phase and clears the delayed shimmer state once
  // tasks arrive or the fetch fails/disconnects.
  private finishInitialLoad_() {
    this.clearInitialLoadTimer_();
    this.isAwaitingInitialLoad_ = false;
    this.showInitialLoadShimmer_ = false;
  }

  // Cancels any scheduled relative-timestamp refresh timer.
  private clearRelativeTimeTimer_() {
    if (this.relativeTimeTimerId_ !== null) {
      WindowProxy.getInstance().clearTimeout(this.relativeTimeTimerId_);
      this.relativeTimeTimerId_ = null;
    }
  }

  // Recomputes `lastUpdatedAge_` relative to current wall-clock time, or clears
  // it when no server generation timestamp is available.
  private updateLastUpdatedText_() {
    if (!this.lastGenerationTime_) {
      this.lastUpdatedAge_ = '';
      return;
    }
    this.lastUpdatedAge_ = formatRelativeAge(
        this.lastGenerationTime_, WindowProxy.getInstance().currentTimeMs());
  }

  // Schedules a self-repeating 60s timer to keep `lastUpdatedAge_` current
  // while connected with a valid server generation timestamp.
  private scheduleRelativeTimeTimer_() {
    this.clearRelativeTimeTimer_();
    if (!this.isConnected || !this.lastGenerationTime_) {
      return;
    }
    this.relativeTimeTimerId_ = WindowProxy.getInstance().setTimeout(() => {
      this.relativeTimeTimerId_ = null;
      if (!this.isConnected || !this.lastGenerationTime_) {
        return;
      }
      this.updateLastUpdatedText_();
      this.scheduleRelativeTimeTimer_();
    }, RELATIVE_TIME_UPDATE_INTERVAL_MS);
  }

  // Filters to sorted active tasks, tracking the total count for the greeting
  // while capping rendered cards at `MAX_VISIBLE_TASKS`.
  private updateTasks_(tasks: LaunchpadTask[]) {
    const activeTasks = getActiveTasks(tasks);
    this.hasLoadedTasks_ = true;
    this.totalActiveTaskCount_ = activeTasks.length;
    this.visibleTasks_ = activeTasks.slice(0, MAX_VISIBLE_TASKS);
    if (activeTasks.length > 0) {
      this.showSampleTasks_ = false;
    }
  }

  // Applies browser generation metadata, advancing `generationState_`, managing
  // the 60s timestamp timer, and syncing loading and error presentation state.
  private applyMetadata_(metadata: TasksGenerationMetadata) {
    // Preserve `hasGenerationError_` while `isGenerating` is true so an
    // in-place refresh from `#errorStateCard` does not flash `#emptyStateCard`
    // before the refresh completes; `syncGenerationState_()` still suppresses
    // `hasError_` during initial generation or when tasks are visible.
    if (!metadata.isGenerating || metadata.hasError) {
      this.hasGenerationError_ = metadata.hasError;
    }
    if (metadata.isGenerating) {
      this.generationState_ = this.generationState_ === 'local-pending' ||
              this.generationState_ === 'local-started' ?
          'local-started' :
          'remote';
    } else if (this.generationState_ === 'local-started') {
      this.generationState_ = 'idle';
      this.generateEpoch_++;
    } else if (this.generationState_ === 'remote') {
      this.generationState_ = 'idle';
    }
    const nextTime = convertMojoTimeToDate(metadata.lastGenerationTime);
    const timeChanged =
        nextTime?.getTime() !== this.lastGenerationTime_?.getTime();
    this.lastGenerationTime_ = nextTime;
    this.updateLastUpdatedText_();
    if (!nextTime) {
      this.clearRelativeTimeTimer_();
    } else if (timeChanged || this.relativeTimeTimerId_ === null) {
      this.scheduleRelativeTimeTimer_();
    }
    this.syncGenerationState_();
  }

  // Latches `activeGenerationMode_` ('initial' vs. 'refresh') once initial
  // task loading completes, then derives `isRunningInitialGeneration_`,
  // `isRefreshing_`, and `hasError_` while suppressing `isRefreshing_` until
  // `#headerActions` is shown.
  private syncGenerationState_() {
    const isGenerating = this.isGenerating_();
    if (!isGenerating) {
      this.activeGenerationMode_ = 'none';
    } else if (
        this.activeGenerationMode_ === 'none' && !this.isAwaitingInitialLoad_) {
      this.activeGenerationMode_ =
          this.totalActiveTaskCount_ === 0 && !this.lastGenerationTime_ ?
          'initial' :
          'refresh';
    }

    this.isRunningInitialGeneration_ = this.showInitialLoadShimmer_ ||
        this.activeGenerationMode_ === 'initial';
    this.isRefreshing_ = !this.isAwaitingInitialLoad_ &&
        !this.isRunningInitialGeneration_ &&
        this.activeGenerationMode_ === 'refresh';
    this.hasError_ = this.isBodyHidden_() ||
            (this.isRefreshing_ && this.visibleTasks_.length > 0) ?
        false :
        this.hasGenerationError_;
  }

  // Fetches cached tasks and generation metadata from `LaunchpadPageHandler`.
  // On the first load, hides body content immediately and arms a 400ms timer to
  // show the shimmer card only if the fetch is slow (e.g., cold server miss).
  // Guards replies with `loadEpoch_` and `generationStateEpoch_` so stale
  // responses cannot overwrite newer observer updates or survive disconnect.
  private async fetchTasks_() {
    if (!this.isConnected) {
      return;
    }
    const loadEpoch = ++this.loadEpoch_;
    const generationStateEpoch = ++this.generationStateEpoch_;
    if (!this.hasLoadedTasks_) {
      this.isAwaitingInitialLoad_ = true;
      this.showInitialLoadShimmer_ = false;
      this.clearInitialLoadTimer_();
      this.initialLoadTimerId_ = WindowProxy.getInstance().setTimeout(() => {
        this.initialLoadTimerId_ = null;
        if (!this.isConnected || !this.isAwaitingInitialLoad_ ||
            loadEpoch !== this.loadEpoch_) {
          return;
        }
        this.showInitialLoadShimmer_ = true;
        this.syncGenerationState_();
      }, INITIAL_LOAD_SHIMMER_DELAY_MS);
    }
    try {
      const {tasks, metadata} =
          await launchpadProxyFactory.getInstance().handler.getTasks();
      if (!this.isConnected) {
        return;
      }
      if (loadEpoch === this.loadEpoch_) {
        this.finishInitialLoad_();
        this.updateTasks_(tasks);
      }
      if (generationStateEpoch === this.generationStateEpoch_) {
        this.applyMetadata_(metadata);
      } else {
        this.syncGenerationState_();
      }
    } catch {
      if (!this.isConnected ||
          (loadEpoch !== this.loadEpoch_ &&
           generationStateEpoch !== this.generationStateEpoch_)) {
        return;
      }
      if (loadEpoch === this.loadEpoch_) {
        this.finishInitialLoad_();
      }
      if (generationStateEpoch === this.generationStateEpoch_) {
        this.hasGenerationError_ = true;
      }
      this.syncGenerationState_();
    }
  }

  // Applies the local `generateTasks()` outcome. On failure (false result or
  // RPC rejection) before observer completion, transitions back to `'idle'`
  // with `hasGenerationError_ = true` so the widget does not wedge in the
  // loading state; on an early `{success: true}` while observer-confirmed
  // generation is still running (`'local-started'`), hands off to `'remote'`
  // until the observer reports completion.
  private finishGenerateTasks_(hasError: boolean) {
    if (hasError) {
      this.hasGenerationError_ = true;
      this.generationState_ = 'idle';
    } else if (this.generationState_ === 'local-started') {
      this.generationState_ = 'remote';
    } else {
      this.hasGenerationError_ = false;
      this.generationState_ = 'idle';
    }
    this.syncGenerationState_();
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'ntp-launchpad-widget': LaunchpadWidgetElement;
  }
}

customElements.define(LaunchpadWidgetElement.is, LaunchpadWidgetElement);

function createLaunchpadElement(): Promise<LaunchpadWidgetElement|null> {
  return Promise.resolve(document.createElement('ntp-launchpad-widget'));
}

export const launchpadDescriptor: ModuleDescriptor = new ModuleDescriptor(
    /*id=*/ 'launchpad', createLaunchpadElement, {resizable: false});
