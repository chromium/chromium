// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '//resources/cr_elements/cr_button/cr_button.js';
import '//resources/cr_elements/cr_input/cr_input.js';
import '//resources/cr_elements/cr_toast/cr_toast.js';
import '/strings.m.js';

import type {CrToastElement} from '//resources/cr_elements/cr_toast/cr_toast.js';
import {assertNotReachedCase} from '//resources/js/assert.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import {CrLitElement} from '//resources/lit/v3_0/lit.rollup.js';

import {getCss} from './app.css.js';
import {getHtml} from './app.html.js';
import type {ClientSessionStartSummary, RecordedEvent, SessionSummary, TaskIngressStatusSnapshot} from './browser_actuator_internals.mojom-webui.js';
import {browserProxyFactory, ClientSessionStartStatus, DownstreamDeliveryStatus, MessageDirection, TaskIngressExecutionMode, TaskIngressRunStateFieldTags, whichTaskIngressRunState} from './browser_actuator_internals.mojom-webui.js';

// TODO(crbug.com/567639192): Truncate only individual `proto_payload` values in
// the backend so transport envelope metadata (sequence numbers, capabilities,
// and subsequent typed_payloads) is always preserved.
const TRUNCATION_SIZE = '8 KB';
export const TRUNCATED_LABEL = `(truncated at ${TRUNCATION_SIZE})`;
export const TRUNCATED_NOTE =
  `Message truncated by the browser at ${TRUNCATION_SIZE}. ` +
  'The text above is incomplete.';

export interface BrowserActuatorInternalsAppElement {
  $: {copyToast: CrToastElement};
}

export class BrowserActuatorInternalsAppElement extends CrLitElement {
  static get is() {
    return 'browser-actuator-internals-app';
  }

  static override get styles() {
    return getCss();
  }

  override render() {
    return getHtml.bind(this)();
  }

  static override get properties() {
    return {
      sessions_: {type: Array},
      clientSessionStarts_: {type: Array},
      taskIngressLoaded_: {type: Boolean},
      taskIngressAvailable_: {type: Boolean},
      taskIngressStatus_: {type: Object},
      useCase_: {type: String},
      changePasswordUrl_: {type: String},
      domain_: {type: String},
      executionMode_: {type: Number},
      startingTask_: {type: Boolean},
      launchError_: {type: String},
    };
  }

  protected readonly actorTaskUiSupported_: boolean = loadTimeData.getBoolean(
    'actorTaskUiSupported',
  );
  protected accessor sessions_: SessionSummary[] = [];
  protected accessor clientSessionStarts_: ClientSessionStartSummary[] = [];
  protected accessor taskIngressLoaded_: boolean = false;
  protected accessor taskIngressAvailable_: boolean = false;
  protected accessor taskIngressStatus_: TaskIngressStatusSnapshot = {
    state: {idle: {}},
    worklogSteps: [],
  };
  protected accessor useCase_: string = 'autoPasswordChange';
  protected accessor changePasswordUrl_: string = '';
  protected accessor domain_: string = '';
  protected accessor executionMode_: TaskIngressExecutionMode =
    TaskIngressExecutionMode.kUnspecified;
  protected accessor startingTask_: boolean = false;
  private accessor launchError_: string = '';

  private listenerIds_: number[] = [];
  private sessionsRequestId_: number = 0;
  private clientSessionStartsRequestId_: number = 0;
  private taskIngressStateRequestId_: number = 0;
  private receivedStatusPush_: boolean = false;

  override connectedCallback() {
    super.connectedCallback();
    const proxy = browserProxyFactory.getInstance();
    this.listenerIds_.push(
      proxy.callbackRouter.onTaskIngressStatusChanged.addListener(
        this.onTaskIngressStatusChanged_.bind(this),
      ),
    );
    void this.refreshSessions_();
    void this.refreshClientSessionStarts_();
    void this.loadTaskIngressState_();
  }

  override disconnectedCallback() {
    super.disconnectedCallback();
    const callbackRouter = browserProxyFactory.getInstance().callbackRouter;
    for (const id of this.listenerIds_) {
      callbackRouter.removeListener(id);
    }
    this.listenerIds_ = [];
  }

  protected isTaskActive_(): boolean {
    const stateTag = whichTaskIngressRunState(this.taskIngressStatus_.state);
    return (
      stateTag === TaskIngressRunStateFieldTags.STARTING ||
      stateTag === TaskIngressRunStateFieldTags.RUNNING
    );
  }

  protected getTaskIngressStatusBadge_(): {label: string, cssClass: string} {
    if (!this.taskIngressAvailable_) {
      return {label: 'Unavailable', cssClass: 'unavailable'};
    }
    const stateTag = whichTaskIngressRunState(this.taskIngressStatus_.state);
    switch (stateTag) {
      case TaskIngressRunStateFieldTags.IDLE:
        return {label: 'Idle', cssClass: 'idle'};
      case TaskIngressRunStateFieldTags.STARTING:
        return {label: 'Starting', cssClass: 'starting'};
      case TaskIngressRunStateFieldTags.RUNNING:
        return {label: 'Running', cssClass: 'running'};
      case TaskIngressRunStateFieldTags.SUCCEEDED:
        return {label: 'Succeeded', cssClass: 'succeeded'};
      case TaskIngressRunStateFieldTags.FAILED:
        return {label: 'Failed', cssClass: 'failed'};
      case TaskIngressRunStateFieldTags.CANCELLED:
        return {label: 'Cancelled', cssClass: 'cancelled'};
      default:
        assertNotReachedCase(stateTag);
    }
  }

  protected getDisplayedError_(): string {
    return this.launchError_ || this.taskIngressStatus_.state.failed || '';
  }

  protected onUseCaseChange_(e: Event) {
    this.useCase_ = (e.target as HTMLSelectElement).value;
  }

  protected onExecutionModeChange_(e: Event) {
    this.executionMode_ = Number(
      (e.target as HTMLSelectElement).value,
    ) as TaskIngressExecutionMode;
  }

  protected onChangePasswordUrlValueChanged_(e: CustomEvent<{value: string}>) {
    this.changePasswordUrl_ = e.detail.value;
  }

  protected onDomainValueChanged_(e: CustomEvent<{value: string}>) {
    this.domain_ = e.detail.value;
  }

  protected async onRefreshClick_() {
    await Promise.all([
      this.refreshSessions_(),
      this.refreshClientSessionStarts_(),
    ]);
  }

  protected async onStartTaskClick_() {
    if (this.isTaskActive_() || this.startingTask_) {
      return;
    }
    const changePasswordUrl = this.changePasswordUrl_.trim();
    if (!URL.canParse(changePasswordUrl)) {
      this.launchError_ = 'Change password URL must be a valid HTTPS URL.';
      return;
    }
    const parsedUrl = new URL(changePasswordUrl);
    if (parsedUrl.protocol !== 'https:') {
      this.launchError_ = 'Change password URL must be a valid HTTPS URL.';
      return;
    }
    if (parsedUrl.username || parsedUrl.password) {
      this.launchError_ =
        'Change password URL must not contain embedded credentials.';
      return;
    }
    this.launchError_ = '';
    this.startingTask_ = true;
    try {
      await browserProxyFactory.getInstance().handler.startTaskIngress({
        params: {
          autoPasswordChange: {
            changePasswordUrl,
            domain: this.domain_.trim(),
          },
        },
        executionMode: this.executionMode_,
      });
    } catch (err) {
      this.launchError_ =
        typeof err === 'string' && err ? err : 'Failed to start task.';
    } finally {
      this.startingTask_ = false;
    }
  }

  protected async onCancelTaskClick_() {
    if (!this.isTaskActive_()) {
      return;
    }
    await browserProxyFactory.getInstance().handler.cancelTaskIngress();
  }

  private onTaskIngressStatusChanged_(status: TaskIngressStatusSnapshot) {
    const previousStateTag = whichTaskIngressRunState(
      this.taskIngressStatus_.state,
    );
    const nextStateTag = whichTaskIngressRunState(status.state);
    this.receivedStatusPush_ = true;
    this.launchError_ = '';
    this.taskIngressStatus_ = status;
    if (nextStateTag !== previousStateTag) {
      void this.refreshSessions_();
      void this.refreshClientSessionStarts_();
    }
  }

  private async loadTaskIngressState_() {
    const requestId = ++this.taskIngressStateRequestId_;
    this.receivedStatusPush_ = false;
    const {status} = await browserProxyFactory
      .getInstance()
      .handler.getTaskIngressState();
    if (!this.isConnected || requestId !== this.taskIngressStateRequestId_) {
      return;
    }
    this.taskIngressAvailable_ = status !== null;
    if (status !== null && !this.receivedStatusPush_) {
      this.taskIngressStatus_ = status;
    }
    this.taskIngressLoaded_ = true;
  }

  private async refreshSessions_() {
    const requestId = ++this.sessionsRequestId_;
    const {sessions} = await browserProxyFactory
      .getInstance()
      .handler.getSessionHistory();
    if (!this.isConnected || requestId !== this.sessionsRequestId_) {
      return;
    }
    this.sessions_ = sessions;
  }

  private async refreshClientSessionStarts_() {
    const requestId = ++this.clientSessionStartsRequestId_;
    const {starts} = await browserProxyFactory
      .getInstance()
      .handler.getClientSessionStarts();
    if (
      !this.isConnected ||
      requestId !== this.clientSessionStartsRequestId_
    ) {
      return;
    }
    this.clientSessionStarts_ = starts;
  }

  protected onShowActorTaskUiClick_() {
    browserProxyFactory.getInstance().handler.showActorTaskUi();
  }

  protected onHideActorTaskUiClick_() {
    browserProxyFactory.getInstance().handler.hideActorTaskUi();
  }

  protected getEventsSummary_(session: SessionSummary): string {
    if (session.events.length < session.totalEvents) {
      return `Events (showing ${session.events.length} of ${
        session.totalEvents
      })`;
    }
    return `Events (${session.events.length})`;
  }

  protected getDirectionLabel_(direction: MessageDirection): string {
    return direction === MessageDirection.kDownstream
      ? 'Downstream'
      : 'Upstream';
  }

  protected getDirectionClass_(direction: MessageDirection): string {
    return direction === MessageDirection.kDownstream
      ? 'downstream'
      : 'upstream';
  }

  protected getClientStartStatusBadge_(
    status: ClientSessionStartStatus,
  ): {label: string, cssClass: string} {
    switch (status) {
      case ClientSessionStartStatus.kPending:
        return {label: 'Pending', cssClass: 'pending'};
      case ClientSessionStartStatus.kGraduated:
        return {label: 'Graduated', cssClass: 'graduated'};
      case ClientSessionStartStatus.kAborted:
        return {label: 'Aborted', cssClass: 'aborted'};
      default:
        assertNotReachedCase(status);
    }
  }

  protected formatHttpResponseCode_(httpResponseCode: number): string {
    if (httpResponseCode === 0) {
      return 'Pending/Unknown';
    }
    if (httpResponseCode < 0) {
      return `Error (${httpResponseCode})`;
    }
    return `HTTP ${httpResponseCode}`;
  }

  protected getStatusLabel_(event: RecordedEvent): string {
    if (event.direction === MessageDirection.kUpstream) {
      return this.formatHttpResponseCode_(event.httpResponseCode);
    }

    switch (event.downstreamStatus) {
      case DownstreamDeliveryStatus.kSuccess:
        return 'Success';
      case DownstreamDeliveryStatus.kFailure:
        return 'Failure';
      case DownstreamDeliveryStatus.kUnknown:
        return 'Unknown';
      default:
        assertNotReachedCase(event.downstreamStatus);
    }
  }

  protected formatTime_(time: Date | null): string {
    if (!time || Number.isNaN(time.getTime())) {
      return 'N/A';
    }
    return time.toISOString();
  }

  protected async onExportClick_() {
    const sessionIds = this.sessions_.map((session) => session.sessionId);
    const {json} = await browserProxyFactory
      .getInstance()
      .handler.exportSessionHistory(sessionIds);
    if (!json) {
      return;
    }
    const timestamp = new Date().toISOString().replace(/[:.]/g, '-');
    this.downloadJson_(json, `browser-actuator-sessions-${timestamp}.json`);
  }

  protected async onCopyClick_() {
    const sessionIds = this.sessions_.map((session) => session.sessionId);
    const {json} = await browserProxyFactory
      .getInstance()
      .handler.exportSessionHistory(sessionIds);
    if (!json) {
      return;
    }
    await navigator.clipboard.writeText(json);
    await this.$.copyToast.show();
  }

  private downloadJson_(json: string, filename: string) {
    const blob = new Blob([json], {type: 'application/json'});
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = filename;
    a.click();
    URL.revokeObjectURL(url);
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'browser-actuator-internals-app': BrowserActuatorInternalsAppElement;
  }
}

customElements.define(
  BrowserActuatorInternalsAppElement.is,
  BrowserActuatorInternalsAppElement,
);
