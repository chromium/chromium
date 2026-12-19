// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview A helper object used by the chrome://intro/default-browser page
 * to interact with the browser.
 */

import {sendWithPromise} from 'chrome://resources/js/cr.js';

export interface DefaultBrowserBrowserProxy {
  // Returns whether pinning Chrome to the taskbar is offered.
  getCanPinToTaskbar(): Promise<boolean>;

  // Called when the user clicks on the "Set as default" button.
  setAsDefaultBrowser(): void;

  // Called when the user clicks on the "Skip" button.
  skipDefaultBrowser(): void;
}

export class DefaultBrowserBrowserProxyImpl implements
    DefaultBrowserBrowserProxy {
  getCanPinToTaskbar() {
    return sendWithPromise<boolean>('getCanPinToTaskbar');
  }

  setAsDefaultBrowser() {
    chrome.send('setAsDefaultBrowser');
  }


  skipDefaultBrowser() {
    chrome.send('skipDefaultBrowser');
  }

  static getInstance(): DefaultBrowserBrowserProxy {
    return instance || (instance = new DefaultBrowserBrowserProxyImpl());
  }

  static setInstance(obj: DefaultBrowserBrowserProxy) {
    instance = obj;
  }
}

let instance: DefaultBrowserBrowserProxy|null = null;
