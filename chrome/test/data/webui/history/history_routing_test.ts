// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/history.js';

import type {HistoryAppElement, HistorySideBarElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl, CrRouter, historyClustersBrowserProxyFactory, MetricsProxyImpl, PageHandlerRemote as HistoryClustersPageHandlerRemote} from 'chrome/browser/resources/history/history.js';
import {assertEquals, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestMetricsProxy} from 'chrome/test/data/webui/history/history_clusters/utils.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {navigateTo} from 'chrome/test/data/webui/history/test_util.js';
import {keyDownOn} from 'chrome/test/data/webui/keyboard_mock_interactions.js';
import {TestMock} from 'chrome/test/data/webui/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome/test/data/webui/test_util.js';
import {loadTimeData} from 'ui/webui/resources/js/load_time_data.js';

[true, false].forEach(isHistoryClustersEnabled => {
  const suitSuffix = isHistoryClustersEnabled ? 'enabled' : 'disabled';
  suite(`routing-test-with-history-clusters-${suitSuffix}`, function() {
    let app: HistoryAppElement;
    let sidebar: HistorySideBarElement;
    let testProxy: TestHistoryBrowserProxy;
    let testMetricsProxy: TestMetricsProxy;

    suiteSetup(() => {
      loadTimeData.overrideValues({
        disableHistoryClusters: 'Disable',
        enableHistoryClusters: 'Enable',
        isHistoryClustersEnabled,
        isHistoryClustersVisible: true,
      });
    });

    setup(function() {
      window.history.replaceState({}, '', '/');
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      CrRouter.resetForTesting();
      const clustersHandler =
          TestMock.fromClass(HistoryClustersPageHandlerRemote);
      const {instance} =
          historyClustersBrowserProxyFactory.createForTest(clustersHandler);
      historyClustersBrowserProxyFactory.setInstance(instance);
      testProxy = new TestHistoryBrowserProxy();
      BrowserProxyImpl.setInstance(testProxy);
      testMetricsProxy = new TestMetricsProxy();
      MetricsProxyImpl.setInstance(testMetricsProxy);
      app = document.createElement('history-app');
      document.body.appendChild(app);

      assertEquals('chrome://history/', window.location.href);
      sidebar = app.$.contentSideBar;
      return microtasksFinished();
    });

    test('changing route changes active view', async () => {
      assertEquals('history', app.$.content.selected);
      assertEquals(app.$.history, app.$.tabsContent.selectedItem);

      navigateTo('/syncedTabs', app);
      await eventToPromise('iron-select', sidebar.$.menu);

      assertEquals('chrome://history/syncedTabs', window.location.href);
      await microtasksFinished();
      assertEquals('syncedTabs', app.$.content.selected);
      assertEquals(
          app.shadowRoot.querySelector('#syncedDevicesScroll'),
          app.$.content.selectedItem);
    });


    test('routing to /grouped may change active view', async () => {
      assertEquals('history', app.$.content.selected);
      assertEquals(app.$.history, app.$.tabsContent.selectedItem);

      navigateTo('/grouped', app);
      await microtasksFinished();

      assertEquals('chrome://history/grouped', window.location.href);
      await microtasksFinished();
      assertEquals('history', app.$.content.selected);
      assertEquals(
          !!app.shadowRoot.querySelector('#history-clusters'),
          isHistoryClustersEnabled);
      assertEquals(
          isHistoryClustersEnabled ?
              app.shadowRoot.querySelector('#history-clusters') :
              app.$.history,
          app.$.tabsContent.selectedItem);
    });

    test('routing to /grouped may update sidebar menu item', async function() {
      assertEquals('chrome://history/', sidebar.$.history.href);
      assertEquals('history', sidebar.$.history.getAttribute('path'));

      navigateTo('/grouped', app);
      await microtasksFinished();
      // Currently selected history view is preserved in sidebar menu item.
      assertEquals(
          isHistoryClustersEnabled ? 'chrome://history/grouped' :
                                     'chrome://history/',
          sidebar.$.history.href);
      assertEquals(
          isHistoryClustersEnabled ? 'grouped' : 'history',
          sidebar.$.history.getAttribute('path'));
    });

    test('route updates from tabs and sidebar menu items', async function() {
      assertEquals('history', sidebar.$.menu.selected);
      assertEquals('chrome://history/', window.location.href);

      sidebar.$.syncedTabs.click();
      await eventToPromise('iron-select', sidebar.$.menu);
      await microtasksFinished();
      assertEquals('syncedTabs', sidebar.$.menu.selected);
      assertEquals('chrome://history/syncedTabs', window.location.href);

      // Currently selected history view is preserved in sidebar menu item.
      keyDownOn(sidebar.$.history, 0, [], ' ');
      await eventToPromise('iron-select', sidebar.$.menu);
      await microtasksFinished();
      assertEquals('history', sidebar.$.menu.selected);
      assertEquals('chrome://history/', window.location.href);

      const groupViewButton =
          app.shadowRoot.querySelector<HTMLElement>('#groupViewButton');
      assertEquals(!!groupViewButton, isHistoryClustersEnabled);

      if (isHistoryClustersEnabled) {
        assertTrue(!!groupViewButton);
        groupViewButton.click();
        await microtasksFinished();
        assertEquals('grouped', sidebar.$.menu.selected);
        assertEquals('chrome://history/grouped', window.location.href);

        keyDownOn(sidebar.$.syncedTabs, 0, [], ' ');
        await eventToPromise('iron-select', sidebar.$.menu);
        await microtasksFinished();
        assertEquals('syncedTabs', sidebar.$.menu.selected);
        assertEquals('chrome://history/syncedTabs', window.location.href);

        // Currently selected history view is preserved in sidebar menu item.
        keyDownOn(sidebar.$.history, 0, [], ' ');
        await eventToPromise('iron-select', sidebar.$.menu);
        await microtasksFinished();
        assertEquals('grouped', sidebar.$.menu.selected);
        assertEquals('chrome://history/grouped', window.location.href);

        groupViewButton.click();
        await microtasksFinished();
        assertEquals('history', sidebar.$.menu.selected);
        assertEquals('chrome://history/', window.location.href);
      }
    });

    test('search updates from route', async function() {
      assertEquals('chrome://history/', window.location.href);
      const searchTerm = 'Mei';
      assertEquals('history', app.$.content.selected);
      navigateTo('/?q=' + searchTerm, app);
      await microtasksFinished();
      assertEquals(searchTerm, app.$.toolbar.searchTerm);
    });

    test('route updates from search', async function() {
      const searchTerm = 'McCree';
      assertEquals('history', app.$.content.selected);
      app.fire('change-query', {search: searchTerm});
      await microtasksFinished();
      assertEquals('chrome://history/?q=' + searchTerm, window.location.href);
    });

    test(
        'search is preserved across tabs and sidebar menu items',
        async function() {
          const searchTerm = 'Soldier76';
          assertEquals('history', sidebar.$.menu.selected);
          navigateTo('/?q=' + searchTerm, app);

          sidebar.$.syncedTabs.click();
          await eventToPromise('iron-select', sidebar.$.menu);
          await microtasksFinished();
          assertEquals('syncedTabs', sidebar.$.menu.selected);
          assertEquals(searchTerm, app.$.toolbar.searchTerm);
          assertEquals(
              'chrome://history/syncedTabs?q=' + searchTerm,
              window.location.href);

          sidebar.$.history.click();
          await eventToPromise('iron-select', sidebar.$.menu);
          await microtasksFinished();
          assertEquals('history', sidebar.$.menu.selected);
          assertEquals(searchTerm, app.$.toolbar.searchTerm);
          assertEquals(
              'chrome://history/?q=' + searchTerm, window.location.href);

          if (isHistoryClustersEnabled) {
            const groupViewButton =
                app.shadowRoot.querySelector<HTMLElement>('#groupViewButton');
            assertTrue(!!groupViewButton);
            groupViewButton.click();
            await microtasksFinished();
            assertEquals('grouped', sidebar.$.menu.selected);
            assertEquals(searchTerm, app.$.toolbar.searchTerm);
            assertEquals(
                'chrome://history/grouped?q=' + searchTerm,
                window.location.href);
          }
        });

    test(
        'routing to chrome://history/syncedTabs works correctly',
        async function() {
          navigateTo('/syncedTabs', app);
          await microtasksFinished();
          assertEquals('chrome://history/syncedTabs', window.location.href);
        });
  });
});

suite('routing-test-with-history-clusters-pref-set', () => {
  let app: HistoryAppElement;
  let testProxy: TestHistoryBrowserProxy;
  let testMetricsProxy: TestMetricsProxy;

  suiteSetup(() => {
    loadTimeData.overrideValues({
      isHistoryClustersEnabled: true,
      isHistoryClustersVisible: true,
      lastSelectedTab: 1,
    });
  });

  setup(function() {
    window.history.replaceState({}, '', '/');
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    CrRouter.resetForTesting();
    testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    testMetricsProxy = new TestMetricsProxy();
    MetricsProxyImpl.setInstance(testMetricsProxy);

    return microtasksFinished();
  });

  function initialize() {
    app = document.createElement('history-app');
    document.body.appendChild(app);
  }

  test(
      'route to non default last selected tab when no url params set ',
      async () => {
        initialize();
        await microtasksFinished();
        assertEquals('chrome://history/grouped', window.location.href);
      });

  test('route to grouped url when last tab is grouped', async () => {
    loadTimeData.overrideValues({lastSelectedTab: 0});
    initialize();
    await microtasksFinished();
    assertEquals('chrome://history/', window.location.href);
    testProxy.handler.reset();

    navigateTo('/grouped', app);
    await microtasksFinished();
    assertEquals('chrome://history/grouped', window.location.href);
    const lastSelectedTab =
        await testProxy.handler.whenCalled('setLastSelectedTab');
    assertEquals(lastSelectedTab, 1);
  });

  test('route to list url when last tab is list', async () => {
    loadTimeData.overrideValues({lastSelectedTab: 0});
    initialize();
    await microtasksFinished();
    assertEquals('chrome://history/', window.location.href);
  });
});
