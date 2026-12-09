// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/settings.js';
import 'chrome://settings/lazy_load.js';

import type {SettingsAppearancePageIndexElement} from 'chrome://settings/settings.js';
import {AppearanceBrowserProxyImpl, loadTimeData, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestAppearanceBrowserProxy} from './test_appearance_browser_proxy.js';

function assertActiveView(
    index: SettingsAppearancePageIndexElement, id: string) {
  assertTrue(!!index.$.viewManager.querySelector(`#${id}.active[slot=view]`));
  assertFalse(
      !!index.$.viewManager.querySelector(`.active[slot=view]:not(#${id})`));
}

suite('AppearancePageIndex', function() {
  let index: SettingsAppearancePageIndexElement;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
    });
    resetRouterForTesting();
    const browserProxy = new TestAppearanceBrowserProxy();
    AppearanceBrowserProxyImpl.setInstance(browserProxy);

    index = document.createElement('settings-appearance-page-index');
    document.body.appendChild(index);
    return microtasksFinished();
  });

  test('Routing', async function() {
    assertTrue(!!index.$.viewManager.querySelector(
        'settings-appearance-page#parent[slot=view]'));
    assertFalse(!!index.$.viewManager.querySelector(
        'settings-appearance-page-v2#parent[slot=view]'));
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
    assertActiveView(index, 'parent');

    Router.getInstance().navigateTo(routes.FONTS);
    await microtasksFinished();
    assertActiveView(index, 'fonts');

    Router.getInstance().navigateTo(routes.APPEARANCE);
    await microtasksFinished();
    assertActiveView(index, 'parent');
  });

  // Minimal (non-exhaustive) tests to ensure SearchableViewContainerMixin is
  // inherited correctly.
  test('Search', async function() {
    // Test that the child view is properly annotated.
    assertTrue(!!index.$.viewManager.querySelector(
        '#fonts[slot=view][data-parent-view-id=parent]'));

    // Test that search finds results in both parent and child views.
    const result = await index.searchContents('Customize fonts');
    assertFalse(result.canceled);
    assertEquals(2, result.matchCount);
    assertFalse(result.wasClearSearch);
  });
});

suite('AppearancePageIndexSettingsRefresh2026', function() {
  let index: SettingsAppearancePageIndexElement;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
    });
    resetRouterForTesting();
    const browserProxy = new TestAppearanceBrowserProxy();
    AppearanceBrowserProxyImpl.setInstance(browserProxy);

    index = document.createElement('settings-appearance-page-index');
    document.body.appendChild(index);
    return microtasksFinished();
  });

  test('Routing', async function() {
    assertFalse(!!index.$.viewManager.querySelector(
        'settings-appearance-page#parent[slot=view]'));
    assertTrue(!!index.$.viewManager.querySelector(
        'settings-appearance-page-v2#parent[slot=view]'));
    assertFalse(!!index.shadowRoot.querySelector('#fonts'));
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
    assertActiveView(index, 'parent');

    Router.getInstance().navigateTo(routes.FONTS);
    await microtasksFinished();
    assertActiveView(index, 'parent');

    Router.getInstance().navigateTo(routes.APPEARANCE);
    await microtasksFinished();
    assertActiveView(index, 'parent');
  });

  test('Search', async function() {
    // Text inside the fonts subpage and removed controls yields no matches
    // under Appearance when SettingsRefresh2026 is enabled.
    for (const query
             of ['Minimum font size',
                 'Customize fonts',
                 'Font size',
                 'Page zoom',
                 'hover preview card',
                 'Show home button',
    ]) {
      const result = await index.searchContents(query);
      assertFalse(result.canceled);
      assertEquals(0, result.matchCount);
      assertFalse(result.wasClearSearch);
      assertTrue(
          !!index.$.viewManager.querySelector('#parent[hidden-by-search]'));
    }

    const result = await index.searchContents('Customize your toolbar');
    assertFalse(result.canceled);
    assertEquals(1, result.matchCount);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));
  });
});
