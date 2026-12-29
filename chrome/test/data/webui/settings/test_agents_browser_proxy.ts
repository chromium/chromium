// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {AgentInfo, AgentsHandlerInterface, Origin, OriginLists} from 'chrome://settings/lazy_load.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestAgentsBrowserProxy extends TestBrowserProxy implements
    AgentsHandlerInterface {
  private agents_: AgentInfo[] = [];
  private originLists_: OriginLists = {
    alwaysAllowed: [],
    alwaysDisallowed: [],
  };
  private addOriginResult_: boolean = true;

  constructor() {
    super([
      'getAgents',
      'setTabAccessAllowed',
      'setAgentPinned',
      'getOriginLists',
      'addAlwaysAllowedOrigin',
      'removeAlwaysAllowedOrigin',
      'addAlwaysDisallowedOrigin',
      'removeAlwaysDisallowedOrigin',
    ]);
  }

  getAgents(): Promise<{agents: AgentInfo[]}> {
    this.methodCalled('getAgents');
    return Promise.resolve({agents: this.agents_});
  }

  setTabAccessAllowed(agentId: string, allowed: boolean): Promise<void> {
    this.methodCalled('setTabAccessAllowed', agentId, allowed);
    return Promise.resolve();
  }

  setAgentPinned(agentId: string, pinned: boolean): Promise<void> {
    this.methodCalled('setAgentPinned', agentId, pinned);
    return Promise.resolve();
  }

  getOriginLists(): Promise<{lists: OriginLists}> {
    this.methodCalled('getOriginLists');
    return Promise.resolve({
      lists: {
        alwaysAllowed: [...this.originLists_.alwaysAllowed],
        alwaysDisallowed: [...this.originLists_.alwaysDisallowed],
      },
    });
  }

  addAlwaysAllowedOrigin(origin: string): Promise<{success: boolean}> {
    this.methodCalled('addAlwaysAllowedOrigin', origin);
    return Promise.resolve({success: this.addOriginResult_});
  }

  removeAlwaysAllowedOrigin(origin: Origin): Promise<void> {
    this.methodCalled('removeAlwaysAllowedOrigin', origin);
    return Promise.resolve();
  }

  addAlwaysDisallowedOrigin(origin: string): Promise<{success: boolean}> {
    this.methodCalled('addAlwaysDisallowedOrigin', origin);
    return Promise.resolve({success: this.addOriginResult_});
  }

  removeAlwaysDisallowedOrigin(origin: Origin): Promise<void> {
    this.methodCalled('removeAlwaysDisallowedOrigin', origin);
    return Promise.resolve();
  }

  setAgents(agents: AgentInfo[]) {
    this.agents_ = agents;
  }

  setOriginLists(lists: OriginLists) {
    this.originLists_ = {
      alwaysAllowed: [...lists.alwaysAllowed],
      alwaysDisallowed: [...lists.alwaysDisallowed],
    };
  }

  setAddOriginResult(success: boolean) {
    this.addOriginResult_ = success;
  }
}
