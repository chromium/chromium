// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import type {A11yCaptionsPageElement} from 'chrome://settings/lazy_load.js';
import {CaptionsBrowserProxyImpl, getLanguageHelperInstance, LanguageHelperImpl} from 'chrome://settings/lazy_load.js';
// clang-format off
// <if expr="is_linux">
import {Router, routes} from 'chrome://settings/settings.js';
// </if>
// <if expr="is_win or is_macosx">
import {assertFalse} from 'chrome://webui-test/chai_assert.js';
// </if>
// clang-format on
import {loadTimeData, PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {getFakeLanguagePrefs} from './fake_language_settings_private.js';
import {TestCaptionsBrowserProxy} from './test_captions_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    ...getFakeLanguagePrefs(),
    {
      key: 'accessibility.captions.live_caption_enabled',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: false,
    },
    {
      key: 'accessibility.captions.live_caption_mask_offensive_words',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: false,
    },
    {
      key: 'accessibility.captions.live_caption_language',
      type: chrome.settingsPrivate.PrefType.STRING,
      value: 'en-US',
    },
    {
      key: 'accessibility.captions.live_translate_enabled',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: false,
    },
    {
      key: 'accessibility.captions.live_translate_target_language',
      type: chrome.settingsPrivate.PrefType.STRING,
      value: 'en',
    },
  ];
}

suite('A11yCaptionsPage', () => {
  let page: A11yCaptionsPageElement;
  let captionsBrowserProxy: TestCaptionsBrowserProxy;

  async function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    page = document.createElement('a11y-captions-page');
    document.body.appendChild(page);
    await microtasksFinished();
  }

  setup(async () => {
    loadTimeData.overrideValues({
      enableLiveCaption: true,
    });

    captionsBrowserProxy = new TestCaptionsBrowserProxy();
    CaptionsBrowserProxyImpl.setInstance(captionsBrowserProxy);

    const prefsProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsProxy);
    PrefService.resetInstanceForTesting();
    const prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    LanguageHelperImpl.resetInstanceForTesting();
    const languageHelper = getLanguageHelperInstance();
    await languageHelper.whenReady();

    await createPage();
  });

  test('renders captions section', () => {
    const section = page.shadowRoot.querySelector('settings-section');
    assertTrue(!!section);
    assertEquals(loadTimeData.getString('captionsTitle'), section.pageTitle);
    assertTrue(!!page.$.captions);
  });

  // <if expr="is_win or is_macosx">
  test('live caption visibility is gated by enableLiveCaption', async () => {
    assertTrue(!!page.shadowRoot.querySelector('settings-live-caption'));

    loadTimeData.overrideValues({enableLiveCaption: false});
    await createPage();
    assertFalse(!!page.shadowRoot.querySelector('settings-live-caption'));
  });

  test('captions row opens system captions dialog', async () => {
    page.$.captions.click();
    await captionsBrowserProxy.whenCalled('openSystemCaptionsDialog');
  });
  // </if>

  // <if expr="is_linux">
  test('captions row navigates to captions route', () => {
    page.$.captions.click();
    assertEquals(routes.CAPTIONS, Router.getInstance().getCurrentRoute());
  });
  // </if>

  test('getCaptionsControl returns captions link row', () => {
    assertEquals(page.$.captions, page.getCaptionsControl());
  });

  test('focusCaptions focuses captions link row', () => {
    page.focusCaptions();
    assertEquals(page.$.captions, page.shadowRoot.activeElement);
  });
});
