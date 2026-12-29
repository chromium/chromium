// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/history.js';

import type {HistoryAppElement, HistorySideBarElement} from 'chrome/browser/resources/history/history.js';
import {BrowserProxyImpl} from 'chrome/browser/resources/history/history.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome/test/data/webui/chai_assert.js';
import {TestHistoryBrowserProxy} from 'chrome/test/data/webui/history/test_browser_proxy.js';
import {navigateTo} from 'chrome/test/data/webui/history/test_util.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';

suite('drawer-test', function() {
  let app: HistoryAppElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const testProxy = new TestHistoryBrowserProxy();
    BrowserProxyImpl.setInstance(testProxy);
    app = document.createElement('history-app');
    document.body.appendChild(app);
    return Promise.all([
      testProxy.handler.whenCalled('queryHistory'),
      microtasksFinished(),
    ]);
  });

  test('drawer has correct selection', async function() {
    navigateTo('/syncedTabs', app);
    app.setHasDrawerForTesting(true);
    await microtasksFinished();

    const drawerLazyRender = app.$.drawer;
    assertTrue(!!drawerLazyRender);

    // Drawer side bar doesn't exist until the first time the drawer is
    // opened.
    let drawerSideBar =
        app.shadowRoot.querySelector<HistorySideBarElement>('#drawer-side-bar');
    assertFalse(!!drawerSideBar);

    const menuButton =
        app.$.toolbar.$.mainToolbar.shadowRoot.querySelector<HTMLElement>(
            '#menuButton');
    assertTrue(!!menuButton);

    menuButton.click();
    const drawer = drawerLazyRender.getIfExists();
    assertTrue(!!drawer);
    assertTrue(drawer.open);
    drawerSideBar =
        app.shadowRoot.querySelector<HistorySideBarElement>('#drawer-side-bar');
    assertTrue(!!drawerSideBar);

    assertEquals('syncedTabs', drawerSideBar.$.menu.selected);
  });

  test('DrawerFitsSideBar', async function() {
    app.setHasDrawerForTesting(true);
    await microtasksFinished();
    app.$.toolbar.$.mainToolbar.shadowRoot
        .querySelector<HTMLElement>('#menuButton')!.click();
    await microtasksFinished();
    const drawer = app.$.drawer.getIfExists();
    assertTrue(!!drawer);
    const sideBar =
        app.shadowRoot.querySelector<HistorySideBarElement>('#drawer-side-bar');
    assertTrue(!!sideBar);
    const dialogRect = drawer.$.dialog.getBoundingClientRect();
    const items = sideBar.shadowRoot.querySelectorAll('.cr-nav-menu-item');
    assertTrue(items.length > 0);
    for (const element of [sideBar, ...items]) {
      const rect = element.getBoundingClientRect();
      assertTrue(
          rect.left >= dialogRect.left - 0.5 &&
              rect.right <= dialogRect.right + 0.5,
          `${element.id}: [${rect.left}, ${rect.right}] outside ` +
              `[${dialogRect.left}, ${dialogRect.right}]`);
    }
  });
});
