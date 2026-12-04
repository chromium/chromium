// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {Agent, PageHandlerInterface} from 'chrome://agents-flyout.top-chrome/agents_flyout.mojom-webui.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestPageHandler extends TestBrowserProxy implements
    PageHandlerInterface {
  private agents_: Agent[] = [];

  constructor() {
    super(['getAgents']);
  }

  setAgents(agents: Agent[]) {
    this.agents_ = agents;
  }

  getAgents() {
    this.methodCalled('getAgents');
    return Promise.resolve({agents: this.agents_});
  }
}
