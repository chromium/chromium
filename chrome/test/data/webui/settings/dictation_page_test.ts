// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {SettingsDictationPageElement} from 'chrome://settings/lazy_load.js';
import {DictationBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import {loadTimeData, PrefsBrowserProxy, PrefService, resetRouterForTesting, Router} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestDictationBrowserProxy} from './test_dictation_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: 'browser.voice_typing_hotkey',
      type: chrome.settingsPrivate.PrefType.STRING,
      value: '',
    },
    {
      key: 'browser.voice_typing_on_device_enabled',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: false,
    },
  ];
}

suite('DictationPage', function() {
  let browserProxy: TestDictationBrowserProxy;
  let page: SettingsDictationPageElement;

  async function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().DICTATION);
    browserProxy.resetResolver('getDictationShortcut');
    browserProxy.resetResolver('getOnDeviceModelSupported');
    page = document.createElement('settings-dictation-page');
    document.body.appendChild(page);
    await browserProxy.whenCalled('getDictationShortcut');
    await microtasksFinished();
  }

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      showAiPage: true,
      showDictationControl: true,
      showDictationOnDeviceSetting: false,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();

    browserProxy = new TestDictationBrowserProxy();
    DictationBrowserProxyImpl.setInstance(browserProxy);

    const prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    await PrefService.getInstance().whenInitialized();

    await createPage();
  });

  teardown(function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
  });

  test('settingsPageLearnMoreShown', () => {
    assertTrue(isVisible(page.$.dictationLearnMoreLabel));
    assertEquals(
        'https://support.google.com/chrome?p=voice_typing',
        page.$.dictationLearnMoreLabel.href);
  });

  test('DictationSectionHostedOnDictationRoute', () => {
    const section = page.shadowRoot.querySelector('settings-dictation-section');
    assertTrue(!!section);
    assertTrue(isVisible(section));
    assertEquals(Router.getInstance().getRoutes().DICTATION, section.route);
  });

  test('DictationPageQueriesOnDeviceSupportOnLoad', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    await createPage();
    await browserProxy.whenCalled('getOnDeviceModelSupported');
    assertEquals(1, browserProxy.getCallCount('getOnDeviceModelSupported'));
  });

  test('SettingsRefresh2026Layout', async () => {
    const legacySubpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!legacySubpage);
    assertFalse(legacySubpage.classList.contains('multi-card'));

    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showDictationOnDeviceSetting: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    await createPage();

    const refreshSubpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!refreshSubpage);
    assertTrue(refreshSubpage.classList.contains('multi-card'));
    const section = page.shadowRoot.querySelector('settings-dictation-section');
    assertTrue(!!section);
    assertTrue(isVisible(section.$.shortcutInput));
    assertTrue(
        isVisible(section.shadowRoot.querySelector('#useOnDeviceModel')));
  });
});
