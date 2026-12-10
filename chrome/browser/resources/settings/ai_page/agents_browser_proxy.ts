// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {sendWithPromise} from 'chrome://resources/js/cr.js';

export interface AgentsBrowserProxy {
  getAutoApprovePermissions(): Promise<boolean>;
  setAutoApprovePermissions(enabled: boolean): void;
}

export class AgentsBrowserProxyImpl implements AgentsBrowserProxy {
  getAutoApprovePermissions(): Promise<boolean> {
    return sendWithPromise('getAutoApprovePermissions');
  }

  setAutoApprovePermissions(enabled: boolean): void {
    chrome.send('setAutoApprovePermissions', [enabled]);
  }

  static getInstance(): AgentsBrowserProxy {
    return instance || (instance = new AgentsBrowserProxyImpl());
  }

  static setInstance(obj: AgentsBrowserProxy) {
    instance = obj;
  }
}

let instance: AgentsBrowserProxy|null = null;
