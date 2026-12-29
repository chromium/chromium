// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {TestBrowserProxy} from 'chrome/test/data/webui/test_browser_proxy.js';
import type {ClickModifiers} from 'ui/base/mojom/window_open_disposition.mojom-webui.js';
import type {ForeignSession, ForeignSessionPageHandlerInterface} from 'ui/webui/resources/cr_components/history/foreign_sessions.mojom-webui.js';

export class FakeForeignSessionPageHandler extends TestBrowserProxy implements
    ForeignSessionPageHandlerInterface {
  private sessions_: ForeignSession[] = [];

  constructor() {
    super([
      'getForeignSessions',
      'openForeignSessionAllTabs',
      'openForeignSessionWindow',
      'openForeignSessionTab',
      'deleteForeignSession',
      'setForeignSessionCollapsed',
      'showUi',
    ]);
  }

  setForeignSessions(sessions: ForeignSession[]) {
    this.sessions_ = sessions;
  }

  getForeignSessions() {
    this.methodCalled('getForeignSessions');
    return Promise.resolve({sessions: structuredClone(this.sessions_)});
  }

  openForeignSessionAllTabs(sessionTag: string) {
    this.methodCalled('openForeignSessionAllTabs', sessionTag);
  }

  openForeignSessionWindow(sessionTag: string, windowId: number) {
    this.methodCalled('openForeignSessionWindow', [sessionTag, windowId]);
  }

  openForeignSessionTab(
      sessionTag: string, tabId: number, modifiers: ClickModifiers) {
    this.methodCalled('openForeignSessionTab', sessionTag, tabId, modifiers);
  }

  deleteForeignSession(sessionTag: string) {
    this.methodCalled('deleteForeignSession', sessionTag);
  }

  setForeignSessionCollapsed(sessionTag: string, collapsed: boolean) {
    this.methodCalled('setForeignSessionCollapsed', sessionTag, collapsed);
  }

  showUi() {
    this.methodCalled('showUi');
  }
}
