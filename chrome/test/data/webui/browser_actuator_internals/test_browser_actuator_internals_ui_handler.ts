// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {BrowserActuatorInternalsUIInterface, ClientSessionStartSummary, SessionSummary, StartTaskIngressRequest, TaskIngressStatusSnapshot} from 'chrome://browser-actuator-internals/browser_actuator_internals.mojom-webui.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestBrowserActuatorInternalsUiHandler extends TestBrowserProxy
    implements BrowserActuatorInternalsUIInterface {
  private sessions_: SessionSummary[] = [];
  private clientSessionStarts_: ClientSessionStartSummary[] = [];
  private exportedJson_: string = '';
  private taskIngressStatus_: TaskIngressStatusSnapshot|null = null;
  private taskIngressStateResolver_: PromiseResolver<{
    status: TaskIngressStatusSnapshot|null,
  }>|null = null;
  private startTaskIngressError_: string|null = null;

  constructor() {
    super([
      'getSessionHistory',
      'getClientSessionStarts',
      'exportSessionHistory',
      'showActorTaskUi',
      'hideActorTaskUi',
      'getTaskIngressState',
      'startTaskIngress',
      'cancelTaskIngress',
    ]);
  }

  setSessions(sessions: SessionSummary[]) {
    this.sessions_ = sessions;
  }

  setClientSessionStarts(starts: ClientSessionStartSummary[]) {
    this.clientSessionStarts_ = starts;
  }

  setExportedJson(json: string) {
    this.exportedJson_ = json;
  }

  setTaskIngressState(status: TaskIngressStatusSnapshot|null) {
    this.taskIngressStatus_ = status;
  }

  deferTaskIngressState(): PromiseResolver<{
    status: TaskIngressStatusSnapshot|null,
  }> {
    this.taskIngressStateResolver_ = new PromiseResolver();
    return this.taskIngressStateResolver_;
  }

  setStartTaskIngressError(error: string|null) {
    this.startTaskIngressError_ = error;
  }

  getSessionHistory(): Promise<{sessions: SessionSummary[]}> {
    this.methodCalled('getSessionHistory');
    return Promise.resolve({sessions: this.sessions_});
  }

  getClientSessionStarts(): Promise<{starts: ClientSessionStartSummary[]}> {
    this.methodCalled('getClientSessionStarts');
    return Promise.resolve({starts: this.clientSessionStarts_});
  }

  exportSessionHistory(sessionIds: string[]): Promise<{json: string}> {
    this.methodCalled('exportSessionHistory', sessionIds);
    return Promise.resolve({json: this.exportedJson_});
  }

  showActorTaskUi() {
    this.methodCalled('showActorTaskUi');
  }

  hideActorTaskUi() {
    this.methodCalled('hideActorTaskUi');
  }

  getTaskIngressState(): Promise<{status: TaskIngressStatusSnapshot|null}> {
    this.methodCalled('getTaskIngressState');
    if (this.taskIngressStateResolver_) {
      const resolver = this.taskIngressStateResolver_;
      this.taskIngressStateResolver_ = null;
      return resolver.promise;
    }
    return Promise.resolve({
      status: this.taskIngressStatus_,
    });
  }

  startTaskIngress(request: StartTaskIngressRequest) {
    this.methodCalled('startTaskIngress', request);
    if (this.startTaskIngressError_ !== null) {
      return Promise.reject(this.startTaskIngressError_);
    }
    return Promise.resolve({});
  }

  cancelTaskIngress(): Promise<void> {
    this.methodCalled('cancelTaskIngress');
    return Promise.resolve();
  }
}
