// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {SettingsHomePageElement} from 'chrome://settings/settings.js';
import {loadTimeData, resetPageVisibilityForTesting, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isChildVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('HomePage', function() {
  let homePage: SettingsHomePageElement;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetPageVisibilityForTesting();
    resetRouterForTesting();

    Router.getInstance().navigateTo(routes.BASIC);
    homePage = document.createElement('settings-home-page');
    document.body.appendChild(homePage);
    await microtasksFinished();
  });

  teardown(function() {
    homePage.remove();
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetPageVisibilityForTesting();
    resetRouterForTesting();
  });

  test('ImportDataButton', async function() {
    assertTrue(isChildVisible(homePage, '#importDataDialogTrigger'));
    const importDataRow =
        homePage.shadowRoot.querySelector<HTMLElement>('#importDataRow');
    assertTrue(!!importDataRow);
    assertEquals(64, importDataRow.getBoundingClientRect().height);

    importDataRow.click();
    await microtasksFinished();
    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());

    homePage.$.importDataDialogTrigger.click();
    await microtasksFinished();
    assertEquals(routes.IMPORT_DATA, Router.getInstance().getCurrentRoute());
  });
});
