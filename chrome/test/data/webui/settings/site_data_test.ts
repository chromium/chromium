// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {SettingsSiteDataElement} from 'chrome://settings/lazy_load.js';
import {ContentSetting, ContentSettingsTypes, SiteSettingsBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import type {CrDialogElement} from 'chrome://settings/settings.js';
import {PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isChildVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';
import {TestSiteSettingsBrowserProxy} from './test_site_settings_browser_proxy.js';
import {createContentSettingTypeToValuePair, createRawSiteException, createSiteSettingsPrefs} from './test_util.js';

// Name of the cookie default content setting pref.
const PREF_NAME = 'generated.cookie_default_content_setting';

function getInitialPrefs() {
  return [
    {
      key: PREF_NAME,
      type: chrome.settingsPrivate.PrefType.STRING,
      value: ContentSetting.ALLOW,
    },
  ];
}

suite('SiteDataTest', function() {
  let page: SettingsSiteDataElement;
  let prefService: PrefService;
  let prefsBrowserProxy: TestPrefsBrowserProxy;
  let siteSettingsBrowserProxy: TestSiteSettingsBrowserProxy;

  setup(async function() {
    siteSettingsBrowserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(siteSettingsBrowserProxy);

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    page = document.createElement('settings-site-data');
    document.body.appendChild(page);
    return microtasksFinished();
  });

  teardown(function() {
    page.remove();
  });

  function getDefaultBlockDialog(): CrDialogElement|null {
    return page.shadowRoot.querySelector<CrDialogElement>(
        '#defaultBlockDialog');
  }

  test('DefaultSettingAllowUpdatesPref', async function() {
    // Start from a different state than 'allow'.
    page.$.defaultSessionOnly.click();
    await eventToPromise('change', page.$.defaultGroup);
    assertEquals(
        prefService.getPref(PREF_NAME).value, ContentSetting.SESSION_ONLY);

    page.$.defaultAllow.click();
    await eventToPromise('change', page.$.defaultGroup);
    assertEquals(prefService.getPref(PREF_NAME).value, ContentSetting.ALLOW);
  });

  test('DefaultSettingSessionOnlyUpdatesPref', async function() {
    // Default is 'allow'.
    assertEquals(prefService.getPref(PREF_NAME).value, ContentSetting.ALLOW);

    page.$.defaultSessionOnly.click();
    await eventToPromise('change', page.$.defaultGroup);
    assertEquals(
        prefService.getPref(PREF_NAME).value, ContentSetting.SESSION_ONLY);
  });

  test('DefaultSettingBlockUpdatesPref', async function() {
    // Default is 'allow'.
    assertEquals(prefService.getPref(PREF_NAME).value, ContentSetting.ALLOW);

    page.$.defaultBlock.click();
    await eventToPromise('change', page.$.defaultGroup);
    await microtasksFinished();
    // Changing to block requires confirmation in the dialog to take effect.
    assertTrue(!!getDefaultBlockDialog());
    page.shadowRoot.querySelector<HTMLElement>(
                       '#defaultBlockDialogConfirm')!.click();
    await microtasksFinished();

    assertNull(getDefaultBlockDialog());
    assertEquals(prefService.getPref(PREF_NAME).value, ContentSetting.BLOCK);
  });

  test('BlockSiteDataFromAllowDontConfirmDialog', async function() {
    // Default is 'allow'.
    assertEquals(prefService.getPref(PREF_NAME).value, ContentSetting.ALLOW);

    page.$.defaultBlock.click();
    await eventToPromise('change', page.$.defaultGroup);
    await microtasksFinished();
    assertTrue(!!getDefaultBlockDialog());
    page.shadowRoot.querySelector<HTMLElement>(
                       '#defaultBlockDialogCancel')!.click();
    await microtasksFinished();

    assertNull(getDefaultBlockDialog());
    assertEquals(prefService.getPref(PREF_NAME).value, ContentSetting.ALLOW);
    assertEquals(page.$.defaultGroup.selected, ContentSetting.ALLOW);
  });

  test('BlockSiteDataFromSessionOnlyDontConfirmDialog', async function() {
    page.$.defaultSessionOnly.click();
    await eventToPromise('change', page.$.defaultGroup);
    assertEquals(
        prefService.getPref(PREF_NAME).value, ContentSetting.SESSION_ONLY);

    page.$.defaultBlock.click();
    await eventToPromise('change', page.$.defaultGroup);
    await microtasksFinished();
    assertTrue(!!getDefaultBlockDialog());
    page.shadowRoot.querySelector<HTMLElement>(
                       '#defaultBlockDialogCancel')!.click();
    await microtasksFinished();

    assertNull(getDefaultBlockDialog());
    assertEquals(
        prefService.getPref(PREF_NAME).value, ContentSetting.SESSION_ONLY);
    assertEquals(page.$.defaultGroup.selected, ContentSetting.SESSION_ONLY);
  });

  test('PrefChangesUpdateDefaultSetting', async function() {
    // Default is 'allow'.
    assertEquals(page.$.defaultGroup.selected, ContentSetting.ALLOW);

    await prefService.setPrefValue(PREF_NAME, ContentSetting.SESSION_ONLY);
    await microtasksFinished();
    assertEquals(page.$.defaultGroup.selected, ContentSetting.SESSION_ONLY);

    await prefService.setPrefValue(PREF_NAME, ContentSetting.BLOCK);
    await microtasksFinished();
    assertEquals(page.$.defaultGroup.selected, ContentSetting.BLOCK);

    await prefService.setPrefValue(PREF_NAME, ContentSetting.ALLOW);
    await microtasksFinished();
    assertEquals(page.$.defaultGroup.selected, ContentSetting.ALLOW);
  });

  test('ExceptionListsReadOnly', async function() {
    // Check all exception lists are read only when the preference
    // reports as managed.
    prefsBrowserProxy.fakeApi.sendPrefChanges([{
      key: PREF_NAME,
      value: ContentSetting.ALLOW,
      enforcement: chrome.settingsPrivate.Enforcement.ENFORCED,
    }]);
    await microtasksFinished();
    let exceptionLists = page.shadowRoot.querySelectorAll('site-list');
    assertEquals(exceptionLists.length, 3);
    for (const list of exceptionLists) {
      assertTrue(list.readOnlyList);
    }

    // Return preference to unmanaged state and check all exception lists
    // are no longer read only.
    prefsBrowserProxy.fakeApi.sendPrefChanges([{
      key: PREF_NAME,
      value: ContentSetting.ALLOW,
      enforcement: undefined,
    }]);
    await microtasksFinished();
    exceptionLists = page.shadowRoot.querySelectorAll('site-list');
    assertEquals(exceptionLists.length, 3);
    for (const list of exceptionLists) {
      assertFalse(list.readOnlyList);
    }
  });

  test('ExceptionsSearch', async function() {
    while (siteSettingsBrowserProxy.getCallCount('getExceptionList') < 3) {
      await microtasksFinished();
    }
    siteSettingsBrowserProxy.resetResolver('getExceptionList');

    const exceptionPrefs = createSiteSettingsPrefs([], [
      createContentSettingTypeToValuePair(
          ContentSettingsTypes.COOKIES,
          [
            createRawSiteException('http://foo-allow.com', {
              embeddingOrigin: '',
            }),
            createRawSiteException('http://foo-session.com', {
              embeddingOrigin: '',
              setting: ContentSetting.SESSION_ONLY,
            }),
            createRawSiteException('http://foo-block.com', {
              embeddingOrigin: '',
              setting: ContentSetting.BLOCK,
            }),
          ]),
    ]);
    const subpage = page.shadowRoot.querySelector('settings-subpage');
    assertTrue(!!subpage);
    subpage.searchTerm = 'foo';
    siteSettingsBrowserProxy.setPrefs(exceptionPrefs);
    await microtasksFinished();

    const exceptionLists = page.shadowRoot.querySelectorAll('site-list');
    assertEquals(exceptionLists.length, 3);

    for (const list of exceptionLists) {
      assertTrue(isChildVisible(list, 'site-list-entry'));
    }

    subpage.searchTerm = 'unrelated.com';
    await microtasksFinished();

    for (const list of exceptionLists) {
      assertFalse(isChildVisible(list, 'site-list-entry'));
    }
  });

  test('ExceptionListsHaveCorrectCookieExceptionType', function() {
    const allowExceptionsList =
        page.shadowRoot.querySelector('#allowExceptionsList');
    assertTrue(!!allowExceptionsList);
    assertEquals(
        'site-data',
        allowExceptionsList.getAttribute('cookies-exception-type'));

    const sessionOnlyExceptionsList =
        page.shadowRoot.querySelector('#sessionOnlyExceptionsList');
    assertTrue(!!sessionOnlyExceptionsList);
    assertEquals(
        'site-data',
        sessionOnlyExceptionsList.getAttribute('cookies-exception-type'));

    const blockExceptionsList =
        page.shadowRoot.querySelector('#blockExceptionsList');
    assertTrue(!!blockExceptionsList);
    assertEquals(
        'combined', blockExceptionsList.getAttribute('cookies-exception-type'));
  });

  test('BlockSiteDataEscapeCancelsDialogAndAllowsReopen', async function() {
    // Default is 'allow' and confirmation dialog is not shown.
    assertEquals(prefService.getPref(PREF_NAME).value, ContentSetting.ALLOW);
    assertEquals(page.$.defaultGroup.selected, ContentSetting.ALLOW);
    assertNull(getDefaultBlockDialog());

    page.$.defaultBlock.click();
    await eventToPromise('change', page.$.defaultGroup);
    await microtasksFinished();
    const dialog = getDefaultBlockDialog();
    assertTrue(!!dialog);

    // Dismissing the dialog via Escape fires 'cancel' on cr-dialog.
    dialog.cancel();
    await microtasksFinished();

    assertNull(getDefaultBlockDialog());
    assertEquals(prefService.getPref(PREF_NAME).value, ContentSetting.ALLOW);
    assertEquals(page.$.defaultGroup.selected, ContentSetting.ALLOW);

    // Re-selecting block must be able to open the confirmation dialog again.
    page.$.defaultBlock.click();
    await eventToPromise('change', page.$.defaultGroup);
    await microtasksFinished();
    assertTrue(!!getDefaultBlockDialog());
  });
});
