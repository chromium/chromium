// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import {isMac, isWindows} from 'chrome://resources/js/platform.js';
import type {ProtectedContentPageElement, SettingsCollapseRadioButtonElement} from 'chrome://settings/lazy_load.js';
import {SiteSettingsBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import {loadTimeData, PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';
import {TestSiteSettingsBrowserProxy} from './test_site_settings_browser_proxy.js';

const ENCRYPTED_MEDIA_PREF = 'webkit.webprefs.encrypted_media_enabled';

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: ENCRYPTED_MEDIA_PREF,
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: true,
    },
  ];
}

suite('ProtectedContentPage', function() {
  let page: ProtectedContentPageElement;
  let prefService: PrefService;
  let prefsBrowserProxy: TestPrefsBrowserProxy;
  let siteSettingsBrowserProxy: TestSiteSettingsBrowserProxy;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    siteSettingsBrowserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(siteSettingsBrowserProxy);
  });

  function createPage() {
    const page = document.createElement('settings-protected-content-page');
    document.body.appendChild(page);
    return page;
  }

  test('ProtectedContentStrings', function() {
    page = createPage();

    const isWinOrMac = isWindows || isMac;

    const description = page.shadowRoot.querySelector('#description');
    assertTrue(!!description);
    assertEquals(
        loadTimeData.getString('siteSettingsProtectedContentDescription'),
        description.textContent.trim());

    const allowedButton =
        page.shadowRoot.querySelector<SettingsCollapseRadioButtonElement>(
            '#allowedButton');
    assertTrue(!!allowedButton);

    const blockedButton =
        page.shadowRoot.querySelector<SettingsCollapseRadioButtonElement>(
            '#blockedButton');
    assertTrue(!!blockedButton);

    assertEquals(
        loadTimeData.getString('siteSettingsProtectedContentAllowed'),
        allowedButton.label);

    assertEquals(
        loadTimeData.getString('siteSettingsProtectedContentBlocked'),
        blockedButton.label);

    assertEquals(
        loadTimeData.getString('siteSettingsProtectedContentBlockedSubLabel'),
        blockedButton.subLabel);

    if (isWinOrMac) {
      assertEquals(
          loadTimeData.getString('siteSettingsProtectedContentAllowedSubLabel'),
          allowedButton.subLabel);
    } else {
      assertFalse(!!allowedButton.subLabel);
    }
  });

  test('EncryptedMediaRadioGroup', async function() {
    page = createPage();

    const allowedButton =
        page.shadowRoot.querySelector<SettingsCollapseRadioButtonElement>(
            '#allowedButton');
    assertTrue(!!allowedButton);
    const blockedButton =
        page.shadowRoot.querySelector<SettingsCollapseRadioButtonElement>(
            '#blockedButton');
    assertTrue(!!blockedButton);

    assertTrue(prefService.getPref<boolean>(ENCRYPTED_MEDIA_PREF).value);

    blockedButton.click();
    await microtasksFinished();
    assertFalse(prefService.getPref<boolean>(ENCRYPTED_MEDIA_PREF).value);

    allowedButton.click();
    await microtasksFinished();
    assertTrue(prefService.getPref<boolean>(ENCRYPTED_MEDIA_PREF).value);
  });
});
