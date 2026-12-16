// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {SettingsDictationPageElement} from 'chrome://settings/lazy_load.js';
import {DictationBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import type {SettingsToggleButtonElement} from 'chrome://settings/settings.js';
import {loadTimeData, PrefsBrowserProxy, PrefService, resetRouterForTesting, Router} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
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
  let prefService: PrefService;

  async function createPage(expectOnDeviceQuery: boolean = false) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().DICTATION);
    browserProxy.resetResolver('getDictationShortcut');
    browserProxy.resetResolver('getOnDeviceModelSupported');
    page = document.createElement('settings-dictation-page');
    document.body.appendChild(page);
    await browserProxy.whenCalled('getDictationShortcut');
    if (expectOnDeviceQuery) {
      await browserProxy.whenCalled('getOnDeviceModelSupported');
    }
    await microtasksFinished();
  }

  function getOnDeviceToggle(): SettingsToggleButtonElement|null {
    return page.shadowRoot.querySelector<SettingsToggleButtonElement>(
        '#useOnDeviceModel');
  }

  setup(async function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      showAiPage: true,
      showDictationControl: true,
      showDictationOnDeviceSetting: false,
      // <if expr="_google_chrome">
      showOnDeviceAiAdvancedSettings: true,
      // </if>
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();

    browserProxy = new TestDictationBrowserProxy();
    DictationBrowserProxyImpl.setInstance(browserProxy);

    const prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    await createPage();
  });

  teardown(function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
  });

  test('ShortcutUpdateSuccess', async () => {
    browserProxy.setDictationShortcutResult(true);

    assertTrue(isVisible(page.$.shortcutInput));

    page.$.shortcutInput.fire('shortcut-updated', 'Ctrl+Shift+D');

    const shortcut = await browserProxy.whenCalled('setDictationShortcut');
    assertEquals('Ctrl+Shift+D', shortcut);
  });

  test('ShortcutUpdateFailedRevertsPref', async () => {
    browserProxy.setDictationShortcutResult(false);
    browserProxy.setDictationShortcutValue('Ctrl+Alt+D');
    await prefService.setPrefValue('browser.voice_typing_hotkey', 'Ctrl+Alt+D');

    assertTrue(isVisible(page.$.shortcutInput));

    page.$.shortcutInput.fire('shortcut-updated', 'InvalidShortcut');

    const shortcut = await browserProxy.whenCalled('setDictationShortcut');
    assertEquals('InvalidShortcut', shortcut);
    await microtasksFinished();

    // Verify element reverted shortcut property back to original pref value.
    assertEquals('Ctrl+Alt+D', page.$.shortcutInput.shortcut);
  });

  test('PrefChangeShowsFormattedShortcutFromBrowser', async () => {
    browserProxy.setDictationShortcutValue('⌃⇧D');
    await prefService.setPrefValue(
        'browser.voice_typing_hotkey', 'Ctrl+Shift+D');
    await microtasksFinished();

    assertEquals('⌃⇧D', page.$.shortcutInput.shortcut);
  });

  test('settingsPageLearnMoreShown', () => {
    assertTrue(isVisible(page.$.dictationLearnMoreLabel));
    assertEquals(
        'https://support.google.com/chrome?p=voice_typing',
        page.$.dictationLearnMoreLabel.href);
  });

  test('OnDeviceToggleHiddenWhenFlagDisabled', () => {
    assertNull(getOnDeviceToggle());
    assertEquals(0, browserProxy.getCallCount('getOnDeviceModelSupported'));
  });

  test('OnDeviceSupportNotQueriedOutsideDictationRoute', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().AI);
    browserProxy.resetResolver('getDictationShortcut');
    browserProxy.resetResolver('getOnDeviceModelSupported');

    page = document.createElement('settings-dictation-page');
    document.body.appendChild(page);
    await browserProxy.whenCalled('getDictationShortcut');
    await microtasksFinished();

    assertEquals(0, browserProxy.getCallCount('getOnDeviceModelSupported'));

    router.navigateTo(router.getRoutes().DICTATION);
    await browserProxy.whenCalled('getOnDeviceModelSupported');
    assertEquals(1, browserProxy.getCallCount('getOnDeviceModelSupported'));
  });

  test('OnDeviceToggleDisabledWhenUnsupported', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    browserProxy.setOnDeviceModelSupported(false);
    await createPage(/*expectOnDeviceQuery=*/ true);

    const toggle = getOnDeviceToggle();
    assertTrue(!!toggle);
    assertTrue(isVisible(toggle));
    assertTrue(toggle.disabled);
    assertFalse(toggle.checked);

    toggle.click();
    await microtasksFinished();

    assertFalse(toggle.checked);
    assertFalse(
        prefService.getPref<boolean>('browser.voice_typing_on_device_enabled')
            .value);
  });

  test('OnDeviceToggleEnabledAndUpdatesPrefWhenSupported', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    browserProxy.setOnDeviceModelSupported(true);
    await createPage(/*expectOnDeviceQuery=*/ true);

    const toggle = getOnDeviceToggle();
    assertTrue(!!toggle);
    assertFalse(toggle.disabled);
    assertFalse(toggle.checked);

    toggle.click();
    await microtasksFinished();

    assertTrue(toggle.checked);
    assertTrue(
        prefService.getPref<boolean>('browser.voice_typing_on_device_enabled')
            .value);
  });

  test('OnDeviceToggleRequeriesSupportOnRouteReturn', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    browserProxy.setOnDeviceModelSupported(false);
    await createPage(/*expectOnDeviceQuery=*/ true);

    const toggle = getOnDeviceToggle();
    assertTrue(!!toggle);
    assertTrue(toggle.disabled);

    browserProxy.resetResolver('getOnDeviceModelSupported');
    browserProxy.setOnDeviceModelSupported(true);
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().AI);
    router.navigateTo(router.getRoutes().DICTATION);
    await browserProxy.whenCalled('getOnDeviceModelSupported');
    await microtasksFinished();

    assertFalse(toggle.disabled);
  });

  // <if expr="_google_chrome">
  test('OnDeviceSubLabelLinkNavigatesToOnDeviceAi', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    await createPage(/*expectOnDeviceQuery=*/ true);

    const toggle = getOnDeviceToggle();
    assertTrue(!!toggle);
    assertTrue(toggle.subLabelWithLink.length > 0);
    assertEquals('', toggle.subLabel);

    toggle.fire('sub-label-link-clicked');

    const router = Router.getInstance();
    assertEquals(router.getRoutes().ON_DEVICE_AI, router.getCurrentRoute());
  });

  test('OnDeviceSubLabelOmitsLinkWithoutOnDeviceAiSubpage', async () => {
    loadTimeData.overrideValues({
      showDictationOnDeviceSetting: true,
      showOnDeviceAiAdvancedSettings: false,
    });
    resetRouterForTesting();
    await createPage(/*expectOnDeviceQuery=*/ true);

    const toggle = getOnDeviceToggle();
    assertTrue(!!toggle);
    assertEquals('', toggle.subLabelWithLink);
    assertTrue(toggle.subLabel.length > 0);
  });
  // </if>

  test('SettingsRefresh2026Layout', async () => {
    const legacySubpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!legacySubpage);
    assertFalse(legacySubpage.classList.contains('multi-card'));

    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showDictationOnDeviceSetting: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    await createPage(/*expectOnDeviceQuery=*/ true);

    const refreshSubpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!refreshSubpage);
    assertTrue(refreshSubpage.classList.contains('multi-card'));
    assertTrue(isVisible(page.$.shortcutInput));
    assertTrue(isVisible(getOnDeviceToggle()));
  });
});
