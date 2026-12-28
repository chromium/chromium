// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {Agent, PageHandlerInterface} from 'chrome://agents-flyout/agents_flyout.mojom-webui.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestPageHandler extends TestBrowserProxy implements
    PageHandlerInterface {
  private agents_: Agent[] = [];
  private pendingGetAgents_: PromiseResolver<{agents: Agent[]}>|null = null;
  // Called when the page calls showUI(), for checking the page state then.
  onShowUI: (() => void)|null = null;

  constructor() {
    super([
      'getAgents',
      'showUI',
      'newConversation',
      'chatAboutTab',
      'openConversation',
      'openShortcut',
      'clickNotification',
    ]);
  }

  setAgents(agents: Agent[]) {
    this.agents_ = agents;
  }

  // Makes the next getAgents() call wait until resolveGetAgents().
  deferGetAgents() {
    this.pendingGetAgents_ = new PromiseResolver();
  }

  resolveGetAgents() {
    this.pendingGetAgents_!.resolve({agents: this.agents_});
    this.pendingGetAgents_ = null;
  }

  getAgents() {
    this.methodCalled('getAgents');
    if (this.pendingGetAgents_) {
      return this.pendingGetAgents_.promise;
    }
    return Promise.resolve({agents: this.agents_});
  }

  // eslint-disable-next-line @typescript-eslint/naming-convention
  showUI() {
    this.onShowUI?.();
    this.methodCalled('showUI');
  }

  newConversation(extensionId: string) {
    this.methodCalled('newConversation', extensionId);
  }

  chatAboutTab(extensionId: string) {
    this.methodCalled('chatAboutTab', extensionId);
  }

  openConversation(extensionId: string, conversationId: string) {
    this.methodCalled('openConversation', [extensionId, conversationId]);
  }

  openShortcut(extensionId: string, shortcutId: string) {
    this.methodCalled('openShortcut', [extensionId, shortcutId]);
  }

  clickNotification(extensionId: string, notificationId: string) {
    this.methodCalled('clickNotification', [extensionId, notificationId]);
  }
}
