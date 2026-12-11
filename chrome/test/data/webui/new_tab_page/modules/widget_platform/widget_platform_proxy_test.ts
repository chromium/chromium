// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {WidgetPlatformProxy} from 'chrome://new-tab-page/lazy_load.js';
import type {PresetDetails, WidgetPlatformPageRemote, WidgetPlatformState} from 'chrome://new-tab-page/new_tab_page.js';
import {WidgetPlatformPageHandlerRemote, widgetPlatformProxyFactory} from 'chrome://new-tab-page/new_tab_page.js';
import {assertDeepEquals, assertEquals} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';

import {installMock} from '../../test_support.js';

function createPresetDetails(id: string, label: string): PresetDetails {
  return {
    id,
    label,
    description: `${label} description`,
    onboardingThumbnailUrl: `chrome://new-tab-page/${id}.png`,
    edited: false,
    sidePanelDescription: `${label} side panel description`,
  };
}

suite('NewTabPageModulesWidgetPlatformProxyTest', () => {
  let handler: TestMock<WidgetPlatformPageHandlerRemote>;
  let callbackRouterRemote: WidgetPlatformPageRemote;

  setup(() => {
    handler = installMock(WidgetPlatformPageHandlerRemote, mock => {
      const {instance, remote} = widgetPlatformProxyFactory.createForTest(mock);
      widgetPlatformProxyFactory.setInstance(instance);
      callbackRouterRemote = remote;
    });
    WidgetPlatformProxy.resetInstanceForTesting();
  });

  teardown(() => {
    WidgetPlatformProxy.resetInstanceForTesting();
  });

  test(
      'deduplicates updateWidgetPlatformState calls and replays cached state',
      async () => {
        const proxy = WidgetPlatformProxy.getInstance();
        const firstReceived: WidgetPlatformState[] = [];
        const secondReceived: WidgetPlatformState[] = [];
        const lateReceived: WidgetPlatformState[] = [];

        const removeFirst =
            proxy.addStateListener(state => firstReceived.push(state));
        const removeSecond =
            proxy.addStateListener(state => secondReceived.push(state));
        assertEquals(1, handler.getCallCount('updateWidgetPlatformState'));

        const initialState: WidgetPlatformState = {
          activePresetId: 'classic',
          layout: [],
          previewing: true,
          browseWidgetsDismissed: false,
        };
        callbackRouterRemote.setWidgetPlatformState(initialState);
        await callbackRouterRemote.$.flushForTesting();

        assertDeepEquals([initialState], firstReceived);
        assertDeepEquals([initialState], secondReceived);

        // Late subscriber receives the cached state synchronously with no new
        // Mojo call.
        const removeLate =
            proxy.addStateListener(state => lateReceived.push(state));
        assertEquals(1, handler.getCallCount('updateWidgetPlatformState'));
        assertDeepEquals([initialState], lateReceived);

        // Unsubscribing stops further notifications without affecting other
        // subscribers.
        removeFirst();
        const updatedState: WidgetPlatformState = {
          activePresetId: 'productivity',
          layout: [
            {moduleId: 'drive', size: {colSpan: 1, rowSpan: 1}, enabled: true},
          ],
          previewing: false,
          browseWidgetsDismissed: false,
        };
        callbackRouterRemote.setWidgetPlatformState(updatedState);
        await callbackRouterRemote.$.flushForTesting();

        assertDeepEquals([initialState], firstReceived);
        assertDeepEquals([initialState, updatedState], secondReceived);
        assertDeepEquals([initialState, updatedState], lateReceived);

        removeSecond();
        removeLate();
      });

  test(
      'deduplicates updatePresetDetails calls and replays cached details',
      async () => {
        const proxy = WidgetPlatformProxy.getInstance();
        const firstReceived: PresetDetails[][] = [];
        const secondReceived: PresetDetails[][] = [];
        const lateReceived: PresetDetails[][] = [];

        const removeFirst =
            proxy.addPresetDetailsListener(p => firstReceived.push(p));
        const removeSecond =
            proxy.addPresetDetailsListener(p => secondReceived.push(p));
        assertEquals(1, handler.getCallCount('updatePresetDetails'));

        const initialPresets = [
          createPresetDetails('classic', 'Classic'),
          createPresetDetails('productivity', 'Productivity'),
        ];
        callbackRouterRemote.setWidgetPresetDetails(initialPresets);
        await callbackRouterRemote.$.flushForTesting();

        assertDeepEquals([initialPresets], firstReceived);
        assertDeepEquals([initialPresets], secondReceived);

        // Late subscriber gets cached details immediately without another RPC.
        const removeLate =
            proxy.addPresetDetailsListener(p => lateReceived.push(p));
        assertEquals(1, handler.getCallCount('updatePresetDetails'));
        assertDeepEquals([initialPresets], lateReceived);

        removeFirst();
        const updatedPresets = [
          ...initialPresets,
          createPresetDetails('custom', 'Custom'),
        ];
        callbackRouterRemote.setWidgetPresetDetails(updatedPresets);
        await callbackRouterRemote.$.flushForTesting();

        assertDeepEquals([initialPresets], firstReceived);
        assertDeepEquals([initialPresets, updatedPresets], secondReceived);
        assertDeepEquals([initialPresets, updatedPresets], lateReceived);

        removeSecond();
        removeLate();
      });

  test('getState resolves on first push and returns latest cached state',
       async () => {
         const proxy = WidgetPlatformProxy.getInstance();
         const pendingState = proxy.getState();

         const initialState: WidgetPlatformState = {
           activePresetId: 'classic',
           layout: [],
           previewing: true,
           browseWidgetsDismissed: false,
         };
         callbackRouterRemote.setWidgetPlatformState(initialState);
         assertDeepEquals(initialState, await pendingState);

         const updatedState: WidgetPlatformState = {
           activePresetId: 'productivity',
           layout: [
             {moduleId: 'drive', size: {colSpan: 1, rowSpan: 1}, enabled: true},
           ],
           previewing: false,
           browseWidgetsDismissed: false,
         };
         callbackRouterRemote.setWidgetPlatformState(updatedState);
         await callbackRouterRemote.$.flushForTesting();
         assertDeepEquals(updatedState, await proxy.getState());
         assertEquals(1, handler.getCallCount('updateWidgetPlatformState'));
       });
});
