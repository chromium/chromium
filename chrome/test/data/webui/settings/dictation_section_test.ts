// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';
import 'chrome://settings/settings.js';

import type {SettingsDictationSectionElement} from 'chrome://settings/lazy_load.js';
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

suite('DictationSection', function() {
  let browserProxy: TestDictationBrowserProxy;
  let section: SettingsDictationSectionElement;
  let prefService: PrefService;

  async function createSection(expectOnDeviceQuery: boolean = false) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().AI);
    browserProxy.resetResolver('getDictationShortcut');
    browserProxy.resetResolver('getOnDeviceModelSupported');
    section = document.createElement('settings-dictation-section');
    section.route = router.getRoutes().AI;
    document.body.appendChild(section);
    await browserProxy.whenCalled('getDictationShortcut');
    if (expectOnDeviceQuery) {
      await browserProxy.whenCalled('getOnDeviceModelSupported');
    }
    await microtasksFinished();
  }

  function getOnDeviceToggle(): SettingsToggleButtonElement|null {
    return section.shadowRoot.querySelector<SettingsToggleButtonElement>(
        '#useOnDeviceModel');
  }

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      showAiPage: true,
      showDictationOnDeviceSetting: false,
      // <if expr="_google_chrome">
      showOnDeviceAiAdvancedSettings: true,
      // </if>
    });
    resetRouterForTesting();

    browserProxy = new TestDictationBrowserProxy();
    DictationBrowserProxyImpl.setInstance(browserProxy);

    const prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    await createSection();
  });

  test('ShortcutUpdateSuccess', async () => {
    browserProxy.setDictationShortcutResult(true);

    assertTrue(isVisible(section.$.shortcutInput));

    section.$.shortcutInput.fire('shortcut-updated', 'Ctrl+Shift+D');

    const shortcut = await browserProxy.whenCalled('setDictationShortcut');
    assertEquals('Ctrl+Shift+D', shortcut);
  });

  test('ShortcutUpdateFailedRevertsPref', async () => {
    browserProxy.setDictationShortcutResult(false);
    browserProxy.setDictationShortcutValue('Ctrl+Alt+D');
    await prefService.setPrefValue('browser.voice_typing_hotkey', 'Ctrl+Alt+D');

    assertTrue(isVisible(section.$.shortcutInput));

    section.$.shortcutInput.fire('shortcut-updated', 'InvalidShortcut');

    const shortcut = await browserProxy.whenCalled('setDictationShortcut');
    assertEquals('InvalidShortcut', shortcut);
    await microtasksFinished();

    // Verify element reverted shortcut property back to original pref value.
    assertEquals('Ctrl+Alt+D', section.$.shortcutInput.shortcut);
  });

  test('PrefChangeShowsFormattedShortcutFromBrowser', async () => {
    browserProxy.setDictationShortcutValue('⌃⇧D');
    await prefService.setPrefValue(
        'browser.voice_typing_hotkey', 'Ctrl+Shift+D');
    await microtasksFinished();

    assertEquals('⌃⇧D', section.$.shortcutInput.shortcut);
  });

  test('OnDeviceToggleHiddenWhenFlagDisabled', () => {
    assertNull(getOnDeviceToggle());
    assertEquals(0, browserProxy.getCallCount('getOnDeviceModelSupported'));
  });

  test('OnDeviceSupportNotQueriedOutsideHostRoute', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().BASIC);
    browserProxy.resetResolver('getDictationShortcut');
    browserProxy.resetResolver('getOnDeviceModelSupported');

    section = document.createElement('settings-dictation-section');
    section.route = router.getRoutes().AI;
    document.body.appendChild(section);
    await browserProxy.whenCalled('getDictationShortcut');
    await microtasksFinished();

    assertEquals(0, browserProxy.getCallCount('getOnDeviceModelSupported'));

    router.navigateTo(router.getRoutes().AI);
    await browserProxy.whenCalled('getOnDeviceModelSupported');
    assertEquals(1, browserProxy.getCallCount('getOnDeviceModelSupported'));
  });

  test('OnDeviceToggleDisabledWhenUnsupported', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    browserProxy.setOnDeviceModelSupported(false);
    await createSection(/*expectOnDeviceQuery=*/ true);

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
    await createSection(/*expectOnDeviceQuery=*/ true);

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
    await createSection(/*expectOnDeviceQuery=*/ true);

    const toggle = getOnDeviceToggle();
    assertTrue(!!toggle);
    assertTrue(toggle.disabled);

    browserProxy.resetResolver('getOnDeviceModelSupported');
    browserProxy.setOnDeviceModelSupported(true);
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().BASIC);
    router.navigateTo(router.getRoutes().AI);
    await browserProxy.whenCalled('getOnDeviceModelSupported');
    await microtasksFinished();

    assertFalse(toggle.disabled);
  });

  // <if expr="_google_chrome">
  test('OnDeviceSubLabelLinkNavigatesToOnDeviceAi', async () => {
    loadTimeData.overrideValues({showDictationOnDeviceSetting: true});
    await createSection(/*expectOnDeviceQuery=*/ true);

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
    await createSection(/*expectOnDeviceQuery=*/ true);

    const toggle = getOnDeviceToggle();
    assertTrue(!!toggle);
    assertEquals('', toggle.subLabelWithLink);
    assertTrue(toggle.subLabel.length > 0);
  });
  // </if>
});
