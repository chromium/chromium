// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';
import 'chrome://settings/settings.js';

import type {SettingsVoiceFeaturesPageElement} from 'chrome://settings/lazy_load.js';
import {DictationBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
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
  ];
}

suite('VoiceFeaturesPage', function() {
  let dictationBrowserProxy: TestDictationBrowserProxy;
  let page: SettingsVoiceFeaturesPageElement;

  async function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const router = Router.getInstance();
    router.navigateTo(router.getRoutes().VOICE_FEATURES);
    dictationBrowserProxy.resetResolver('getDictationShortcut');
    page = document.createElement('settings-voice-features-page');
    document.body.appendChild(page);
    await dictationBrowserProxy.whenCalled('getDictationShortcut');
    await microtasksFinished();
  }

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      showAiPage: true,
      showVoiceFeaturesPage: true,
      showTtcControl: true,
      showDictationControl: true,
      showDictationOnDeviceSetting: false,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();

    dictationBrowserProxy = new TestDictationBrowserProxy();
    DictationBrowserProxyImpl.setInstance(dictationBrowserProxy);

    PrefsBrowserProxy.setInstance(new TestPrefsBrowserProxy(getInitialPrefs()));
    PrefService.resetInstanceForTesting();
    await PrefService.getInstance().whenInitialized();

    await createPage();
  });

  teardown(function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
  });

  test('BothSectionsShownWhenBothEnabled', () => {
    assertTrue(isVisible(page.shadowRoot.querySelector('#ttcSection')));
    assertTrue(isVisible(page.shadowRoot.querySelector('#dictationSection')));
  });

  test('OnlyDictationSectionShownWhenTtcDisabled', async () => {
    loadTimeData.overrideValues({showTtcControl: false});
    await createPage();

    assertFalse(!!page.shadowRoot.querySelector('#ttcSection'));
    assertTrue(isVisible(page.shadowRoot.querySelector('#dictationSection')));
  });

  test('TtcLearnMoreShown', () => {
    const learnMore =
        page.shadowRoot.querySelector<HTMLAnchorElement>('#ttcLearnMoreLabel');
    assertTrue(!!learnMore);
    assertTrue(isVisible(learnMore));
    assertEquals('https://www.google.com/', learnMore.href);
  });

  test('DictationLearnMoreShown', () => {
    const learnMore = page.shadowRoot.querySelector<HTMLAnchorElement>(
        '#dictationLearnMoreLabel');
    assertTrue(!!learnMore);
    assertTrue(isVisible(learnMore));
    assertEquals(
        'https://support.google.com/chrome?p=voice_typing', learnMore.href);
  });

  test('DictationSectionHostedOnVoiceFeaturesRoute', () => {
    const section = page.shadowRoot.querySelector('settings-dictation-section');
    assertTrue(!!section);
    assertTrue(isVisible(section));
    assertEquals(
        Router.getInstance().getRoutes().VOICE_FEATURES, section.route);
  });

  test('DictationSectionHiddenWhenDictationDisabled', async () => {
    loadTimeData.overrideValues({showDictationControl: false});
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    dictationBrowserProxy.resetResolver('getDictationShortcut');

    page = document.createElement('settings-voice-features-page');
    document.body.appendChild(page);
    await microtasksFinished();

    assertTrue(isVisible(page.shadowRoot.querySelector('#ttcSection')));
    assertNull(page.shadowRoot.querySelector('#dictationSection'));
    assertEquals(0, dictationBrowserProxy.getCallCount('getDictationShortcut'));
  });

  test('SettingsRefresh2026Layout', async () => {
    const legacySubpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!legacySubpage);
    assertFalse(legacySubpage.classList.contains('multi-card'));

    loadTimeData.overrideValues({settingsRefresh2026: 'settings-refresh-2026'});
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    await createPage();

    const refreshSubpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!refreshSubpage);
    assertTrue(refreshSubpage.classList.contains('multi-card'));
    assertTrue(isVisible(page.shadowRoot.querySelector('#dictationSection')));
  });
});
