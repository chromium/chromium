// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import type {SettingsAgentsPageElement} from 'chrome://settings/lazy_load.js';
import {PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

const AUTO_APPROVE_PERMISSIONS_PREF = 'agents.auto_approve_permissions';

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: AUTO_APPROVE_PERMISSIONS_PREF,
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: false,
    },
  ];
}

suite('AgentsPage', function() {
  let subpage: SettingsAgentsPageElement;
  let prefService: PrefService;
  let prefsBrowserProxy: TestPrefsBrowserProxy;

  setup(async function() {
    prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();
  });

  function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    subpage = document.createElement('settings-agents-page');
    document.body.appendChild(subpage);
    return microtasksFinished();
  }

  test('autoApprovePermissionsToggle', async () => {
    await createPage();

    const toggle = subpage.shadowRoot.querySelector('settings-toggle-button');
    assertTrue(!!toggle);
    assertFalse(toggle.checked);
    assertFalse(
        prefService.getPref<boolean>(AUTO_APPROVE_PERMISSIONS_PREF).value);

    toggle.click();
    await prefsBrowserProxy.fakeApi.whenCalled('setPref');
    await microtasksFinished();
    assertTrue(toggle.checked);
    assertTrue(
        prefService.getPref<boolean>(AUTO_APPROVE_PERMISSIONS_PREF).value);
    assertTrue(
        prefsBrowserProxy.fakeApi.prefs[AUTO_APPROVE_PERMISSIONS_PREF]!.value);

    prefsBrowserProxy.fakeApi.resetResolver('setPref');
    toggle.click();
    await prefsBrowserProxy.fakeApi.whenCalled('setPref');
    await microtasksFinished();
    assertFalse(toggle.checked);
    assertFalse(
        prefService.getPref<boolean>(AUTO_APPROVE_PERMISSIONS_PREF).value);
    assertFalse(
        prefsBrowserProxy.fakeApi.prefs[AUTO_APPROVE_PERMISSIONS_PREF]!.value);
  });

  test('updatesFromPrefChange', async () => {
    await createPage();

    const toggle = subpage.shadowRoot.querySelector('settings-toggle-button');
    assertTrue(!!toggle);
    assertFalse(toggle.checked);

    prefsBrowserProxy.fakeApi.sendPrefChanges(
        [{key: AUTO_APPROVE_PERMISSIONS_PREF, value: true}]);
    await microtasksFinished();
    assertTrue(toggle.checked);

    prefsBrowserProxy.fakeApi.sendPrefChanges(
        [{key: AUTO_APPROVE_PERMISSIONS_PREF, value: false}]);
    await microtasksFinished();
    assertFalse(toggle.checked);
  });
});
