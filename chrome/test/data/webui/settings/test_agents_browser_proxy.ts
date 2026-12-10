// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {AgentsBrowserProxy} from 'chrome://settings/lazy_load.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestAgentsBrowserProxy extends TestBrowserProxy implements
    AgentsBrowserProxy {
  private autoApprovePermissions_: boolean = false;

  constructor() {
    super([
      'getAutoApprovePermissions',
      'setAutoApprovePermissions',
    ]);
  }

  getAutoApprovePermissions(): Promise<boolean> {
    this.methodCalled('getAutoApprovePermissions');
    return Promise.resolve(this.autoApprovePermissions_);
  }

  setGetAutoApprovePermissionsResponse(enabled: boolean) {
    this.autoApprovePermissions_ = enabled;
  }

  setAutoApprovePermissions(enabled: boolean) {
    this.methodCalled('setAutoApprovePermissions', enabled);
  }
}
