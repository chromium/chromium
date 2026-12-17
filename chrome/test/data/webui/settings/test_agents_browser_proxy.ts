// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {AgentInfo, AgentsHandlerInterface} from 'chrome://settings/lazy_load.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestAgentsBrowserProxy extends TestBrowserProxy implements
    AgentsHandlerInterface {
  private agents_: AgentInfo[] = [];

  constructor() {
    super(['getAgents']);
  }

  getAgents(): Promise<{agents: AgentInfo[]}> {
    this.methodCalled('getAgents');
    return Promise.resolve({agents: this.agents_});
  }

  setAgents(agents: AgentInfo[]) {
    this.agents_ = agents;
  }
}
