// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://tabs-from-other-devices/app.js';

import type {ForeignSession, ForeignSessionTab} from 'chrome://resources/cr_components/history/foreign_sessions.mojom-webui.js';
import {browserProxyFactory, ForeignSessionPageHandlerRemote} from 'chrome://resources/cr_components/history/foreign_sessions.mojom-webui.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {TabsFromOtherDevicesAppElement} from 'chrome://tabs-from-other-devices/app.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createTab(overrides: Partial<ForeignSessionTab> = {}):
    ForeignSessionTab {
  return {
    direction: 'ltr',
    remoteIconUrlForUma: '',
    sessionId: 1,
    timestamp: 1000,
    timestampDisplayStr: '2 mins ago',
    title: 'Example',
    url: 'https://example.com/',
    windowId: 1,
    ...overrides,
  };
}

function createSession(
    tag: string, name: string, tabs: ForeignSessionTab[] = []): ForeignSession {
  return {
    tag,
    name,
    modifiedTime: '2 mins ago',
    timestamp: 1000,
    collapsed: false,
    windows: tabs.length > 0 ? [{timestamp: 1000, sessionId: 1, tabs}] : [],
  };
}

suite('TabsFromOtherDevicesAppTest', () => {
  let app: TabsFromOtherDevicesAppElement;
  let handler: TestMock<ForeignSessionPageHandlerRemote>&
      ForeignSessionPageHandlerRemote;

  async function createApp(sessions: ForeignSession[] = []) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = TestMock.fromClass(ForeignSessionPageHandlerRemote);
    handler.setPromiseResolveFor('getForeignSessions', {sessions});
    const {instance} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);

    app = document.createElement('tabs-from-other-devices-app');
    document.body.appendChild(app);
    await handler.whenCalled('showUi');
    await microtasksFinished();
  }

  test('ShowsEmptyStateWhenNoSessions', async () => {
    await createApp();
    assertEquals(1, handler.getCallCount('getForeignSessions'));
    const emptyMessage = app.shadowRoot.querySelector('.empty-message');
    assertTrue(!!emptyMessage);
    assertEquals(
        loadTimeData.getString('noSyncedResults'),
        emptyMessage.textContent.trim());
    assertEquals(0, app.shadowRoot.querySelectorAll('.tab').length);
  });

  test('RendersTabsForFirstSession', async () => {
    await createApp([
      createSession('phone', 'Pixel', [createTab({title: 'News'})]),
      createSession('laptop', 'Chromebook', [createTab({title: 'Docs'})]),
    ]);
    const tabs = app.shadowRoot.querySelectorAll('.tab');
    assertEquals(1, tabs.length);
    assertEquals(
        'News', tabs[0]!.querySelector('.tab-title')!.textContent.trim());
  });
});
