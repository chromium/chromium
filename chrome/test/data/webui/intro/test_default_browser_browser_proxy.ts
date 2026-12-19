// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DefaultBrowserBrowserProxy} from 'chrome://intro/default_browser/browser_proxy.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';

export class TestDefaultBrowserBrowserProxy extends TestBrowserProxy implements
    DefaultBrowserBrowserProxy {
  private canPinToTaskbar_: boolean = false;

  constructor() {
    super([
      'getCanPinToTaskbar',
      'setAsDefaultBrowser',
      'skipDefaultBrowser',
    ]);
  }

  setCanPinToTaskbar(canPin: boolean) {
    this.canPinToTaskbar_ = canPin;
  }

  getCanPinToTaskbar() {
    this.methodCalled('getCanPinToTaskbar');
    return Promise.resolve(this.canPinToTaskbar_);
  }

  setAsDefaultBrowser() {
    this.methodCalled('setAsDefaultBrowser');
  }

  skipDefaultBrowser() {
    this.methodCalled('skipDefaultBrowser');
  }
}
