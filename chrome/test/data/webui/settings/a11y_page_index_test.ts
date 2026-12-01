// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import type {SettingsA11yPageIndexElement} from 'chrome://settings/lazy_load.js';
import {loadTimeData, PrefService, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function assertActiveView(index: SettingsA11yPageIndexElement, id: string) {
  assertTrue(!!index.$.viewManager.querySelector(`#${id}.active[slot=view]`));
  assertFalse(
      !!index.$.viewManager.querySelector(`.active[slot=view]:not(#${id})`));
}

suite('A11yPageIndex', function() {
  let index: SettingsA11yPageIndexElement;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
    });
    resetPageVisibilityForTesting();
    resetRouterForTesting();

    await PrefService.getInstance().whenInitialized();
    index = document.createElement('settings-a11y-page-index');
    document.body.appendChild(index);
    return microtasksFinished();
  });

  test('Routing', async function() {
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
    assertActiveView(index, 'parent');
    assertFalse(!!index.shadowRoot.querySelector('#fonts'));

    Router.getInstance().navigateTo(routes.ACCESSIBILITY);
    await microtasksFinished();
    assertActiveView(index, 'parent');

    // <if expr="is_linux">
    Router.getInstance().navigateTo(routes.CAPTIONS);
    await microtasksFinished();
    assertActiveView(index, 'captions');
    // </if>

    Router.getInstance().navigateTo(routes.BASIC);
    await microtasksFinished();
    assertActiveView(index, 'parent');

    // Navigating to routes.FONTS when SettingsRefresh2026 is disabled should
    // not switch away from the active view.
    Router.getInstance().navigateTo(routes.FONTS);
    await microtasksFinished();
    assertActiveView(index, 'parent');
  });

  // Minimal (non-exhaustive) tests to ensure SearchableViewContainerMixinLit is
  // inherited correctly.
  test('Search', async function() {
    let result = await index.searchContents('Add accessibility features');
    assertFalse(result.canceled);
    assertEquals(1, result.matchCount);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));

    result = await index.searchContents('Customize fonts');
    assertFalse(result.canceled);
    assertEquals(0, result.matchCount);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent[hidden-by-search]'));

    result = await index.searchContents('');
    assertFalse(result.canceled);
    assertEquals(0, result.matchCount);
    assertTrue(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));
  });
});

suite('A11yPageIndexSettingsRefresh2026', function() {
  let index: SettingsA11yPageIndexElement;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
    });
    resetPageVisibilityForTesting();
    resetRouterForTesting();

    await PrefService.getInstance().whenInitialized();
    index = document.createElement('settings-a11y-page-index');
    document.body.appendChild(index);
    return microtasksFinished();
  });

  test('Routing', async function() {
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
    assertActiveView(index, 'parent');

    Router.getInstance().navigateTo(routes.ACCESSIBILITY);
    await microtasksFinished();
    assertActiveView(index, 'parent');

    Router.getInstance().navigateTo(routes.FONTS);
    await microtasksFinished();
    assertActiveView(index, 'fonts');

    Router.getInstance().navigateTo(routes.BASIC);
    await microtasksFinished();
    assertActiveView(index, 'parent');
  });

  test('Search', async function() {
    assertTrue(!!index.$.viewManager.querySelector(
        '#fonts[slot=view][data-parent-view-id=parent][no-search]'));

    // Text inside the fonts subpage is skipped while no-search is set, so
    // searching for it does not crash and hides the parent view.
    let result = await index.searchContents('Minimum font size');
    assertFalse(result.canceled);
    assertEquals(0, result.matchCount);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent[hidden-by-search]'));

    result = await index.searchContents('Add accessibility features');
    assertFalse(result.canceled);
    assertEquals(1, result.matchCount);
    assertFalse(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));

    result = await index.searchContents('');
    assertFalse(result.canceled);
    assertEquals(0, result.matchCount);
    assertTrue(result.wasClearSearch);
    assertTrue(
        !!index.$.viewManager.querySelector('#parent:not([hidden-by-search])'));
  });
});
