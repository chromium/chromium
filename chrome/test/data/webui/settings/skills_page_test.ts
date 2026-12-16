// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import type {SettingsSkillsPageElement} from 'chrome://settings/lazy_load.js';
import {loadTimeData, OpenWindowProxyImpl, PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: 'skills.enabled',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: true,
    },
  ];
}

suite('SkillsPage', function() {
  let openWindowProxy: TestOpenWindowProxy;
  let subpage: SettingsSkillsPageElement;
  let prefService: PrefService;

  setup(async function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);

    const prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);
  });

  teardown(function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    openWindowProxy.reset();
  });

  function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    subpage = document.createElement('settings-skills-page');
    document.body.appendChild(subpage);
    return microtasksFinished();
  }

  test('skillsToggle', async () => {
    await createPage();

    const toggle = subpage.shadowRoot.querySelector('settings-toggle-button');
    assertTrue(!!toggle);

    // Default should be true.
    assertTrue(prefService.getPref<boolean>('skills.enabled').value);
    assertTrue(toggle.checked);

    // Toggle to false.
    toggle.click();
    assertFalse(prefService.getPref<boolean>('skills.enabled').value);
    assertFalse(toggle.checked);

    // Toggle back to true.
    toggle.click();
    assertTrue(prefService.getPref<boolean>('skills.enabled').value);
    assertTrue(toggle.checked);
  });

  test('skillsGalleryLink', async function() {
    await createPage();

    const linkRow =
        subpage.shadowRoot.querySelector<HTMLElement>('#skillsGalleryLink');
    assertTrue(!!linkRow);

    linkRow.click();
    const url = await openWindowProxy.whenCalled('openUrl');
    assertEquals('chrome://skills', url);
  });

  test('legacyLayoutWhenRefreshDisabled', async function() {
    await createPage();

    const settingsSubpage =
        subpage.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!settingsSubpage);
    assertFalse(settingsSubpage.classList.contains('multi-card'));
  });

  test('settingsRefresh2026Layout', async function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    await createPage();

    const settingsSubpage =
        subpage.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!settingsSubpage);
    assertTrue(settingsSubpage.classList.contains('multi-card'));

    const toggle =
        subpage.shadowRoot.querySelector<HTMLElement>('#skillsToggle');
    assertTrue(!!toggle);
    assertTrue(isVisible(toggle));

    const columnedSection = subpage.shadowRoot.querySelector<HTMLElement>(
        '.settings-columned-section');
    assertTrue(!!columnedSection);
    assertTrue(isVisible(columnedSection));

    const linkRow =
        subpage.shadowRoot.querySelector<HTMLElement>('#skillsGalleryLink');
    assertTrue(!!linkRow);
    assertTrue(isVisible(linkRow));
  });
});
