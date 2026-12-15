// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {PageHandlerRemote} from '../../chrome_shortcuts.mojom-webui.js';
import {PageHandler} from '../../chrome_shortcuts.mojom-webui.js';

export interface ChromeShortcutsProxy {
  handler: PageHandlerRemote;
}

export class ChromeShortcutsProxyImpl implements ChromeShortcutsProxy {
  handler: PageHandlerRemote;

  constructor(handler: PageHandlerRemote) {
    this.handler = handler;
  }

  static getInstance(): ChromeShortcutsProxy {
    return instance ||
        (instance = new ChromeShortcutsProxyImpl(PageHandler.getRemote()));
  }

  static setInstance(newInstance: ChromeShortcutsProxy) {
    instance = newInstance;
  }
}

let instance: ChromeShortcutsProxy|null = null;
