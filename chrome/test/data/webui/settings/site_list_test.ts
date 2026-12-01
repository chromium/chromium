// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/** @fileoverview Suite of tests for site-list. */

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {AddSiteDialogElement, SettingsEditExceptionDialogElement, SiteException, SiteListElement} from 'chrome://settings/lazy_load.js';
import {ContentSetting, ContentSettingsTypes, CookiesExceptionType, SITE_EXCEPTION_WILDCARD, SiteSettingsBrowserProxyImpl, SiteSettingSource} from 'chrome://settings/lazy_load.js';
import {loadTimeData, Router} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertNotEquals, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isChildVisible, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestSiteSettingsBrowserProxy} from './test_site_settings_browser_proxy.js';
import type {SiteSettingsPref} from './test_util.js';
import {createContentSettingTypeToValuePair, createRawSiteException, createSiteSettingsPrefs} from './test_util.js';

/**
 * An example pref with 2 blocked location items and 2 allowed. This pref
 * is also used for the All Sites category and therefore needs values for
 * all types, even though some might be blank.
 */
function createPrefsGeolocation(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.GEOLOCATION,
        [
          createRawSiteException('https://bar-allow.com:443', {
            embeddingOrigin: '',
          }),
          createRawSiteException('https://foo-allow.com:443', {
            embeddingOrigin: '',
          }),
          createRawSiteException('https://bar-block.com:443', {
            setting: ContentSetting.BLOCK,
            embeddingOrigin: '',
          }),
          createRawSiteException('https://foo-block.com:443', {
            setting: ContentSetting.BLOCK,
            embeddingOrigin: '',
          }),
        ]),
  ]);
}

/**
 * An example pref that is empty.
 */
function createPrefsGeolocationEmpty(): SiteSettingsPref {
  return createSiteSettingsPrefs([], []);
}

/**
 * An example pref with mixed schemes (present and absent).
 */
function createPrefsMixedSchemes(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.GEOLOCATION,
        [
          createRawSiteException('https://foo-allow.com', {
            source: SiteSettingSource.POLICY,
          }),
          createRawSiteException('bar-allow.com'),
        ]),
  ]);
}

/**
 * An example pref with exceptions with origins and patterns from
 * different providers.
 */
function createPrefsMixedProvider(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.GEOLOCATION,
        [
          createRawSiteException('https://[*.]foo.com', {
            setting: ContentSetting.BLOCK,
            source: SiteSettingSource.POLICY,
          }),
          createRawSiteException('https://bar.foo.com', {
            setting: ContentSetting.BLOCK,
            source: SiteSettingSource.POLICY,
          }),
          createRawSiteException('https://[*.]foo.com', {
            setting: ContentSetting.BLOCK,
            source: SiteSettingSource.POLICY,
          }),
        ]),
  ]);
}

/**
 * An example pref with with and without embeddingOrigin.
 */
function createPrefsMixedEmbeddingOrigin(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.IMAGES,
        [
          createRawSiteException('https://foo.com', {
            embeddingOrigin: 'https://example.com',
          }),
          createRawSiteException('https://bar.com', {
            embeddingOrigin: '',
          }),
        ]),
  ]);
}

/**
 * An example pref with file system write
 */
function createPrefsFileSystemWrite(): SiteSettingsPref {
  return createSiteSettingsPrefs(
      [], [createContentSettingTypeToValuePair(
              ContentSettingsTypes.FILE_SYSTEM_WRITE,
              [createRawSiteException('http://foo.com', {
                setting: ContentSetting.BLOCK,
              })])]);
}

/**
 * An example pref with multiple categories and multiple allow/block
 * state.
 */
function createPrefsVarious(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.GEOLOCATION,
        [
          createRawSiteException('https://foo.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException('https://bar.com', {
            embeddingOrigin: '',
          }),
        ]),
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.NOTIFICATIONS,
        [
          createRawSiteException('https://google.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException('https://bar.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException('https://foo.com', {
            embeddingOrigin: '',
          }),
        ]),
  ]);
}

/**
 * An example pref with 1 allowed location item.
 */
function createPrefsOneEnabled(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.GEOLOCATION,
        [createRawSiteException('https://foo-allow.com:443', {
          embeddingOrigin: '',
          type: ContentSettingsTypes.GEOLOCATION,
        })]),
  ]);
}

/**
 * An example pref with 1 blocked location item.
 */
function createPrefsOneDisabled(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.GEOLOCATION,
        [createRawSiteException('https://foo-block.com:443', {
          embeddingOrigin: '',
          setting: ContentSetting.BLOCK,
        })]),
  ]);
}

/**
 * An example pref with 1 allowed notification item.
 */
function createPrefsOneEnabledNotification(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.NOTIFICATIONS,
        [createRawSiteException('https://foo-allow.com:443', {
          embeddingOrigin: '',
          type: ContentSettingsTypes.NOTIFICATIONS,
          setting: ContentSetting.ALLOW,
        })]),
  ]);
}

/**
 * An example pref with 1 blocked notification item.
 */
function createPrefsOneDisabledNotification(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.NOTIFICATIONS,
        [createRawSiteException('https://foo-block.com:443', {
          embeddingOrigin: '',
          type: ContentSettingsTypes.NOTIFICATIONS,
          setting: ContentSetting.BLOCK,
        })]),
  ]);
}

/**
 * An example pref with 2 allowed notification item.
 */
function createPrefsTwoEnabledNotification(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.NOTIFICATIONS,
        [
          createRawSiteException('https://foo-allow1.com:443', {
            embeddingOrigin: '',
            type: ContentSettingsTypes.NOTIFICATIONS,
            setting: ContentSetting.ALLOW,
          }),
          createRawSiteException('https://foo-allow2.com:443', {
            embeddingOrigin: '',
            type: ContentSettingsTypes.NOTIFICATIONS,
            setting: ContentSetting.ALLOW,
          }),
        ]),
  ]);
}

/**
 * An example pref with 2 blocked notification item.
 */
function createPrefsTwoDisabledNotification(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.NOTIFICATIONS,
        [
          createRawSiteException('https://foo-block1.com:443', {
            embeddingOrigin: '',
            type: ContentSettingsTypes.NOTIFICATIONS,
            setting: ContentSetting.BLOCK,
          }),
          createRawSiteException('https://foo-block2.com:443', {
            embeddingOrigin: '',
            type: ContentSettingsTypes.NOTIFICATIONS,
            setting: ContentSetting.BLOCK,
          }),
        ]),
  ]);
}

/**
 * An example Cookies pref with 1 in each of the three categories.
 */
function createPrefsSessionOnly(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.COOKIES,
        [
          createRawSiteException('http://foo-block.com', {
            embeddingOrigin: '',
            setting: ContentSetting.BLOCK,
          }),
          createRawSiteException('http://foo-allow.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException('http://foo-session.com', {
            embeddingOrigin: '',
            setting: ContentSetting.SESSION_ONLY,
          }),
        ]),
  ]);
}

/**
 * An example Cookies pref with mixed incognito and regular settings.
 */
function createPrefsIncognito(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.COOKIES,
        [
          // foo.com is blocked for regular sessions.
          createRawSiteException('http://foo.com', {
            embeddingOrigin: '',
            setting: ContentSetting.BLOCK,
          }),
          // bar.com is an allowed incognito item.
          createRawSiteException('http://bar.com', {
            embeddingOrigin: '',
            incognito: true,
          }),
          // foo.com is allowed in incognito (overridden).
          createRawSiteException('http://foo.com', {
            embeddingOrigin: '',
            incognito: true,
          }),
        ]),
  ]);
}

/**
 * An example Javascript pref with a chrome-extension:// scheme.
 */
function createPrefsChromeExtension(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.JAVASCRIPT,
        [createRawSiteException(
            'chrome-extension://cfhgfbfpcbnnbibfphagcjmgjfjmojfa/', {
              embeddingOrigin: '',
              setting: ContentSetting.BLOCK,
            })]),
  ]);
}

/**
 * An example pref with 1 embargoed location item.
 */
function createPrefsEmbargo(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.GEOLOCATION,
        [createRawSiteException('https://foo-block.com:443', {
          embeddingOrigin: '',
          setting: ContentSetting.BLOCK,
          isEmbargoed: true,
        })]),
  ]);
}

/**
 * An example pref with Isolated Web App having notification.
 */
function createPrefsIsolatedWebApp(): SiteSettingsPref {
  const iwaOrigin = 'isolated-app://helloworldhelloworldhelloworldhe';
  const nonIwaOrigin = 'https://bar.com';
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.NOTIFICATIONS,
        [
          createRawSiteException(iwaOrigin, {
            embeddingOrigin: '',
            setting: ContentSetting.ALLOW,
            displayName: iwaOrigin,
          }),
          createRawSiteException(nonIwaOrigin, {
            embeddingOrigin: '',
            displayName: nonIwaOrigin,
          }),
        ]),
  ]);
}

/**
 * An example pref with mixed cookies exception types: 2 exceptions with primary
 * pattern wildcard, 2 exceptions with secondary pattern wildcard and 1
 * exception with both patterns set.
 */
function createPrefsMixedCookiesExceptionTypes(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.COOKIES,
        [
          createRawSiteException('http://foo-block.com', {
            embeddingOrigin: '',
            setting: ContentSetting.BLOCK,
          }),
          createRawSiteException('http://foo-allow.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException('http://bar-allow.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException('http://baz-allow.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException(SITE_EXCEPTION_WILDCARD, {
            embeddingOrigin: 'http://3pc-block.com',
            setting: ContentSetting.BLOCK,
          }),
          createRawSiteException(SITE_EXCEPTION_WILDCARD, {
            embeddingOrigin: 'http://3pc-allow.com',
          }),
          createRawSiteException('http://mixed-primary-allow.com', {
            embeddingOrigin: 'http://mixed-secondary-allow.com',
          }),
        ]),
  ]);
}

/**
 * An example pref with mixed cookies exception types: 2 each for 1p allow, 1p
 * block, 3p allow, and 3p block.
 */
function createPrefsMixedCookiesExceptionTypes2(): SiteSettingsPref {
  return createSiteSettingsPrefs([], [
    createContentSettingTypeToValuePair(
        ContentSettingsTypes.COOKIES,
        [
          createRawSiteException('http://1p-foo-allow.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException('http://1p-bar-allow.com', {
            embeddingOrigin: '',
          }),
          createRawSiteException('http://1p-foo-block.com', {
            embeddingOrigin: '',
            setting: ContentSetting.BLOCK,
          }),
          createRawSiteException('http://1p-bar-block.com', {
            embeddingOrigin: '',
            setting: ContentSetting.BLOCK,
          }),
          createRawSiteException(SITE_EXCEPTION_WILDCARD, {
            embeddingOrigin: 'http://3p-foo-allow.com',
          }),
          createRawSiteException(SITE_EXCEPTION_WILDCARD, {
            embeddingOrigin: 'http://3p-bar-allow.com',
          }),
          createRawSiteException(SITE_EXCEPTION_WILDCARD, {
            embeddingOrigin: 'http://3p-foo-block.com',
            setting: ContentSetting.BLOCK,
          }),
          createRawSiteException(SITE_EXCEPTION_WILDCARD, {
            embeddingOrigin: 'http://3p-bar-block.com',
            setting: ContentSetting.BLOCK,
          }),
        ]),
  ]);
}

suite('SiteListEmbargoedOrigin', function() {
  /**
   * A site list element created before each test.
   */
  let testElement: SiteListElement;

  /**
   * The mock proxy object to use during test.
   */
  let browserProxy: TestSiteSettingsBrowserProxy;

  // Initialize a site-list before each test.
  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('site-list');
    testElement.searchFilter = '';
    document.body.appendChild(testElement);
  });

  teardown(function() {
    // The code being tested changes the Route. Reset so that state is not
    // leaked across tests.
    Router.getInstance().resetRouteForTesting();
  });

  /**
   * Configures the test element for a particular category.
   */
  function setUpCategory(
      category: ContentSettingsTypes, subtype: ContentSetting,
      prefs: SiteSettingsPref) {
    browserProxy.setPrefs(prefs);
    testElement.categorySubtype = subtype;
    testElement.category = category;
  }

  test('embargoed origin site description', async function() {
    const contentType = ContentSettingsTypes.GEOLOCATION;
    const prefsEmbargo = createPrefsEmbargo();
    setUpCategory(contentType, ContentSetting.BLOCK, prefsEmbargo);
    const result = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    assertEquals(contentType, result);

    // Validate that the sites gets populated from pre-canned prefs.
    assertEquals(1, testElement.sites.length);
    assertEquals(
        prefsEmbargo.exceptions[contentType][0]!.origin,
        testElement.sites[0]!.origin);
    assertTrue(testElement.sites[0]!.isEmbargoed);
    // Validate that embargoed site has correct subtitle.
    const siteListEntry =
        testElement.$.listContainer.querySelector('site-list-entry');
    assertTrue(!!siteListEntry);
    assertEquals(
        loadTimeData.getString('siteSettingsSourceEmbargo'),
        siteListEntry.$.siteDescription.textContent.trim());
  });
});

suite('SiteListCookiesExceptionTypes', function() {
  /**
   * A site list element created before each test.
   */
  let testElement: SiteListElement;

  /**
   * The mock proxy object to use during test.
   */
  let browserProxy: TestSiteSettingsBrowserProxy;

  // Initialize a site-list before each test.
  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('site-list');
    testElement.searchFilter = '';
    document.body.appendChild(testElement);
  });

  /**
   * Configures the test element for a particular category.
   */
  function setUpCategory(
      category: ContentSettingsTypes, subtype: ContentSetting,
      prefs: SiteSettingsPref) {
    browserProxy.setPrefs(prefs);
    testElement.categorySubtype = subtype;
    testElement.category = category;
  }

  test('only shows third party cookies exceptions', async function() {
    testElement.cookiesExceptionType = CookiesExceptionType.THIRD_PARTY;
    setUpCategory(
        ContentSettingsTypes.COOKIES, ContentSetting.ALLOW,
        createPrefsMixedCookiesExceptionTypes());
    await browserProxy.whenCalled('getExceptionList');
    assertEquals(1, testElement.sites.length);
    assertEquals(testElement.sites[0]!.embeddingOrigin, 'http://3pc-allow.com');
  });

  test('only shows site data cookies exceptions', async function() {
    testElement.cookiesExceptionType = CookiesExceptionType.SITE_DATA;
    setUpCategory(
        ContentSettingsTypes.COOKIES, ContentSetting.ALLOW,
        createPrefsMixedCookiesExceptionTypes());
    await browserProxy.whenCalled('getExceptionList');
    assertEquals(4, testElement.sites.length);
    assertEquals(testElement.sites[0]!.origin, 'http://foo-allow.com');
    assertEquals(testElement.sites[1]!.origin, 'http://bar-allow.com');
    assertEquals(testElement.sites[2]!.origin, 'http://baz-allow.com');
    assertEquals(
        testElement.sites[3]!.origin, 'http://mixed-primary-allow.com');
    assertEquals(
        testElement.sites[3]!.embeddingOrigin,
        'http://mixed-secondary-allow.com');
  });

  test('shows all cookies exceptions', async function() {
    testElement.cookiesExceptionType = CookiesExceptionType.COMBINED;
    setUpCategory(
        ContentSettingsTypes.COOKIES, ContentSetting.ALLOW,
        createPrefsMixedCookiesExceptionTypes());
    await browserProxy.whenCalled('getExceptionList');
    assertEquals(5, testElement.sites.length);
    assertEquals(testElement.sites[0]!.origin, 'http://foo-allow.com');
    assertEquals(testElement.sites[1]!.origin, 'http://bar-allow.com');
    assertEquals(testElement.sites[2]!.origin, 'http://baz-allow.com');
    assertEquals(testElement.sites[3]!.embeddingOrigin, 'http://3pc-allow.com');
    assertEquals(
        testElement.sites[4]!.origin, 'http://mixed-primary-allow.com');
    assertEquals(
        testElement.sites[4]!.embeddingOrigin,
        'http://mixed-secondary-allow.com');
  });
});

suite('SiteListPopulatedWhileHidden', function() {
  /**
   * A site list element created before each test.
   */
  let testElement: SiteListElement;

  /**
   * The container holding |testElement|, used to hide and show it.
   */
  let container: HTMLElement;

  /**
   * The mock proxy object to use during test.
   */
  let browserProxy: TestSiteSettingsBrowserProxy;

  // Initialize a site-list inside a hidden container before each test. This
  // mimics Settings stamping a view into a <cr-view-manager> view that has not
  // been made visible yet.
  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    container = document.createElement('div');
    container.style.display = 'none';
    document.body.appendChild(container);
    testElement = document.createElement('site-list');
    testElement.searchFilter = '';
    container.appendChild(testElement);
  });

  teardown(function() {
    Router.getInstance().resetRouteForTesting();
  });

  function getEntryCount(): number {
    return testElement.$.listContainer.querySelectorAll('site-list-entry')
        .length;
  }

  /**
   * Waits for |count| site-list-entry elements to be rendered, then asserts
   * that this actually happened.
   */
  async function waitForEntryCount(count: number): Promise<void> {
    await microtasksFinished();
    assertEquals(count, getEntryCount());
  }

  // Regression test for crbug.com/555774396: third-party cookie exceptions
  // fetched while the page was still hidden must be rendered once the page
  // becomes visible, rather than staying invisible until the user edits the
  // list.
  test('third party cookie exceptions render once shown', async function() {
    testElement.cookiesExceptionType = CookiesExceptionType.THIRD_PARTY;
    browserProxy.setPrefs(createPrefsMixedCookiesExceptionTypes());
    testElement.categorySubtype = ContentSetting.ALLOW;
    testElement.category = ContentSettingsTypes.COOKIES;

    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    // The data has been fetched, but nothing is shown while hidden.
    assertEquals(1, testElement.sites.length);
    assertFalse(isChildVisible(testElement, 'site-list-entry'));

    // Showing the element must render the already-fetched exceptions, without
    // any further changes to the exception list.
    container.style.display = '';
    await waitForEntryCount(1);
    assertTrue(isChildVisible(testElement, 'site-list-entry'));
  });

  test('site data exceptions render once shown', async function() {
    testElement.cookiesExceptionType = CookiesExceptionType.SITE_DATA;
    browserProxy.setPrefs(createPrefsMixedCookiesExceptionTypes());
    testElement.categorySubtype = ContentSetting.ALLOW;
    testElement.category = ContentSettingsTypes.COOKIES;

    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    assertEquals(4, testElement.sites.length);
    assertFalse(isChildVisible(testElement, 'site-list-entry'));

    container.style.display = '';
    await waitForEntryCount(4);
    assertTrue(isChildVisible(testElement, 'site-list-entry'));
  });
});

// TODO(crbug.com/41439813, crbug.com/40123519): Flaky test. When it is fixed,
// merge SiteListDisabled back into SiteList.
suite('DISABLED_SiteList', function() {
  /**
   * A site list element created before each test.
   */
  let testElement: SiteListElement;

  /**
   * The mock proxy object to use during test.
   */
  let browserProxy: TestSiteSettingsBrowserProxy;

  // Initialize a site-list before each test.
  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('site-list');
    testElement.searchFilter = '';
    document.body.appendChild(testElement);
  });

  teardown(function() {
    // The code being tested changes the Route. Reset so that state is not
    // leaked across tests.
    Router.getInstance().resetRouteForTesting();
  });

  /**
   * Configures the test element for a particular category.
   */
  function setUpCategory(
      category: ContentSettingsTypes, subtype: ContentSetting,
      prefs: SiteSettingsPref) {
    browserProxy.setPrefs(prefs);
    testElement.cookiesExceptionType = CookiesExceptionType.COMBINED;
    testElement.categorySubtype = subtype;
    testElement.category = category;
  }

  test('list items shown and clickable when data is present', async function() {
    const contentType = ContentSettingsTypes.GEOLOCATION;
    const prefsGeolocation = createPrefsGeolocation();
    setUpCategory(contentType, ContentSetting.ALLOW, prefsGeolocation);
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    // Required for firstItem to be found below.
    await microtasksFinished();
    assertEquals(contentType, actualContentType);

    // Validate that the sites gets populated from pre-canned prefs.
    assertEquals(2, testElement.sites.length);
    assertEquals(
        prefsGeolocation.exceptions[contentType][0]!.origin,
        testElement.sites[0]!.origin);
    assertEquals(
        prefsGeolocation.exceptions[contentType][1]!.origin,
        testElement.sites[1]!.origin);

    // Validate that the sites are shown in UI and can be selected.
    const siteListEntry =
        testElement.shadowRoot.querySelector('site-list-entry');
    assertTrue(!!siteListEntry);
    const clickable =
        siteListEntry.shadowRoot.querySelector<HTMLElement>('.middle');
    assertTrue(!!clickable);
    clickable.click();
    assertEquals(
        prefsGeolocation.exceptions[contentType][0]!.origin,
        Router.getInstance().getQueryParameters().get('site'));
  });
});

suite('SiteList', function() {
  /**
   * A site list element created before each test.
   */
  let testElement: SiteListElement;

  /**
   * The mock proxy object to use during test.
   */
  let browserProxy: TestSiteSettingsBrowserProxy;

  // Initialize a site-list before each test.
  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('site-list');
    testElement.searchFilter = '';
    document.body.appendChild(testElement);
  });

  teardown(function() {
    closeActionMenu();
    // The code being tested changes the Route. Reset so that state is not
    // leaked across tests.
    Router.getInstance().resetRouteForTesting();
  });

  /**
   * Opens the action menu for a particular element in the list.
   */
  async function openActionMenu(index: number): Promise<void> {
    const siteListEntry =
        testElement.$.listContainer.querySelectorAll('site-list-entry')[index];
    assertTrue(!!siteListEntry);
    const actionMenuButton: HTMLElement|null =
        siteListEntry.shadowRoot.querySelector('#actionMenuButton');
    assertTrue(!!actionMenuButton);
    actionMenuButton.click();
    await microtasksFinished();
  }

  /** Closes the action menu. */
  function closeActionMenu() {
    const menu = testElement.shadowRoot.querySelector('cr-action-menu');
    assertTrue(!!menu);
    if (menu.open) {
      menu.close();
    }
  }

  /**
   * Asserts the menu looks as expected.
   */
  function assertMenu(items: string[]) {
    const menu = testElement.shadowRoot.querySelector('cr-action-menu');
    assertTrue(!!menu);
    const menuItems = menu.querySelectorAll('button:not([hidden])');
    assertEquals(items.length, menuItems.length);
    for (let i = 0; i < items.length; i++) {
      assertEquals(items[i], menuItems[i]!.textContent.trim());
    }
  }

  /**
   * Configures the test element for a particular category.
   */
  function setUpCategory(
      category: ContentSettingsTypes, subtype: ContentSetting,
      prefs: SiteSettingsPref) {
    browserProxy.setPrefs(prefs);
    testElement.cookiesExceptionType = CookiesExceptionType.COMBINED;
    testElement.categorySubtype = subtype;
    testElement.category = category;
  }

  test('read-only attribute', async function() {
    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
        createPrefsVarious());
    await browserProxy.whenCalled('getExceptionList');
    // Flush to be sure list container is populated.
    await microtasksFinished();
    const siteListEntry =
        testElement.shadowRoot.querySelector('site-list-entry');
    assertTrue(!!siteListEntry);

    assertTrue(isChildVisible(siteListEntry, '#actionMenuButton'));
    testElement.toggleAttribute('read-only-list', true);
    await microtasksFinished();
    assertFalse(isChildVisible(siteListEntry, '#actionMenuButton'));
    testElement.removeAttribute('read-only-list');
    await microtasksFinished();
    assertTrue(isChildVisible(siteListEntry, '#actionMenuButton'));
  });

  test('getExceptionList API used', async function() {
    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
        createPrefsGeolocationEmpty());
    const contentType = await browserProxy.whenCalled('getExceptionList');
    assertEquals(ContentSettingsTypes.GEOLOCATION, contentType);
  });

  /**
   * Creates test |SiteSettingsPref|s with 2 allowed and 2 blocked
   * sites for the given ContentSettingsTypes.
   */
  function create2AllowAnd2BlockPrefs(type: ContentSettingsTypes):
      SiteSettingsPref {
    return createSiteSettingsPrefs([], [
      createContentSettingTypeToValuePair(
          type,
          [
            createRawSiteException('https://bar-allow.com:443'),
            createRawSiteException('https://foo-allow.com:443'),
            createRawSiteException('https://bar-block.com:443', {
              setting: ContentSetting.BLOCK,
            }),
            createRawSiteException('https://foo-block.com:443', {
              setting: ContentSetting.BLOCK,
            }),
          ]),
    ]);
  }

  // Runs the system permission warning test for a given content type.
  async function systemPermissionWarningTest(
      category: ContentSettingsTypes, categoryName: string): Promise<void> {
    setUpCategory(
        category, ContentSetting.ALLOW, create2AllowAnd2BlockPrefs(category));
    const contentType = await browserProxy.whenCalled('getExceptionList');
    assertEquals(category, contentType);
    assertEquals(2, testElement.sites.length);

    for (const disabled of [true, false]) {
      const blockedPermissions = disabled ? [category] : [];
      webUIListenerCallback('osGlobalPermissionChanged', blockedPermissions);
      await microtasksFinished();

      const warningElement = testElement.$.category.querySelector<HTMLElement>(
          '#systemPermissionDeclinedWarning');
      assertTrue(!!warningElement);
      const linkElement =
          warningElement.querySelector('#openSystemSettingsLink');
      if (!disabled) {
        assertFalse(isVisible(warningElement));
        assertEquals('', warningElement.textContent.trim());
        assertNull(linkElement);
        return;
      }

      assertTrue(isVisible(warningElement));
      const variant =
          warningElement.innerHTML.includes('Chromium') ? 'Chromium' : 'Chrome';
      assertEquals(
          `To use your ${categoryName} on these sites,` +
              ` give ${variant} access in system settings`,
          warningElement.textContent.trim());
      assertTrue(!!linkElement);
      // Check that the link covers the right part of the warning.
      assertEquals('system settings', linkElement.innerHTML);
      // This is needed for the <a> to look like a link.
      assertEquals('#', linkElement.getAttribute('href'));
      // This is needed for accessibility. First letter if the category name is
      // capitalized.
      assertEquals(
          `System Settings: ${
              categoryName.replace(/^\w/, (c) => c.toUpperCase())}`,
          linkElement.getAttribute('aria-label'));

      linkElement.dispatchEvent(new MouseEvent('click'));
      const contentTypeArg =
          await browserProxy.whenCalled('openSystemPermissionSettings');
      assertEquals(category, contentTypeArg);

      // The link must keep working after unrelated re-renders of the list.
      browserProxy.resetResolver('openSystemPermissionSettings');
      testElement.searchFilter = 'unrelated';
      await microtasksFinished();
      testElement.searchFilter = '';
      await microtasksFinished();
      const linkAfterRerender =
          warningElement.querySelector('#openSystemSettingsLink');
      assertTrue(!!linkAfterRerender);
      assertEquals(
          linkElement.getAttribute('aria-label'),
          linkAfterRerender.getAttribute('aria-label'));
      linkAfterRerender.dispatchEvent(new MouseEvent('click'));
      assertEquals(
          category,
          await browserProxy.whenCalled('openSystemPermissionSettings'));
    }
  }

  test('System permission warning for camera', async function() {
    await systemPermissionWarningTest(ContentSettingsTypes.CAMERA, 'camera');
  });

  test('System permission warning for microphone', async function() {
    await systemPermissionWarningTest(ContentSettingsTypes.MIC, 'microphone');
  });

  test('System permission warning for location', async function() {
    await systemPermissionWarningTest(
        ContentSettingsTypes.GEOLOCATION, 'location');
  });

  test('Empty list', async function() {
    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
        createPrefsGeolocationEmpty());
    const contentType = await browserProxy.whenCalled('getExceptionList');
    assertEquals(ContentSettingsTypes.GEOLOCATION, contentType);
    assertEquals(0, testElement.sites.length);
    assertEquals(ContentSetting.ALLOW, testElement.categorySubtype);
    assertFalse(testElement.$.category.hidden);
  });

  test('initial ALLOW state is correct', async function() {
    const prefsGeolocation = createPrefsGeolocation();
    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
        prefsGeolocation);
    const contentType: ContentSettingsTypes =
        await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(ContentSettingsTypes.GEOLOCATION, contentType);
    assertEquals(2, testElement.sites.length);
    assertEquals(
        prefsGeolocation.exceptions[contentType][0]!.origin,
        testElement.sites[0]!.origin);
    assertEquals(
        prefsGeolocation.exceptions[contentType][1]!.origin,
        testElement.sites[1]!.origin);
    assertEquals(ContentSetting.ALLOW, testElement.categorySubtype);
    await openActionMenu(0);
    assertMenu(['Block', 'Edit', 'Remove']);
    assertFalse(testElement.$.category.hidden);
  });

  test('action menu closes when list changes', async function() {
    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
        createPrefsGeolocation());
    const actionMenu = testElement.shadowRoot.querySelector('cr-action-menu');
    assertTrue(!!actionMenu);

    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();  // Populates action menu.
    await openActionMenu(0);
    assertTrue(actionMenu.open);
    browserProxy.resetResolver('getExceptionList');

    // Simulate a change in the underlying model.
    webUIListenerCallback(
        'contentSettingSitePermissionChanged',
        ContentSettingsTypes.GEOLOCATION);
    await browserProxy.whenCalled('getExceptionList');
    // Check that the action menu was closed.
    assertFalse(actionMenu.open);
  });

  test('exceptions are not reordered in non-ALL_SITES', async function() {
    const prefsMixedProvider = createPrefsMixedProvider();
    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.BLOCK,
        prefsMixedProvider);
    const contentType: ContentSettingsTypes =
        await browserProxy.whenCalled('getExceptionList');
    assertEquals(ContentSettingsTypes.GEOLOCATION, contentType);
    assertEquals(3, testElement.sites.length);
    for (let i = 0; i < testElement.sites.length; ++i) {
      const exception = prefsMixedProvider.exceptions[contentType][i]!;
      assertEquals(exception.origin, testElement.sites[i]!.origin);

      let expectedControlledBy =
          chrome.settingsPrivate.ControlledBy.PRIMARY_USER;
      if (exception.source === SiteSettingSource.EXTENSION ||
          exception.source === SiteSettingSource.HOSTED_APP) {
        expectedControlledBy = chrome.settingsPrivate.ControlledBy.EXTENSION;
      } else if (exception.source === SiteSettingSource.POLICY) {
        expectedControlledBy = chrome.settingsPrivate.ControlledBy.USER_POLICY;
      }

      assertEquals(expectedControlledBy, testElement.sites[i]!.controlledBy);
    }
  });

  test('initial BLOCK state is correct', async function() {
    const contentType = ContentSettingsTypes.GEOLOCATION;
    const categorySubtype = ContentSetting.BLOCK;
    const prefsGeolocation = createPrefsGeolocation();
    setUpCategory(contentType, categorySubtype, prefsGeolocation);
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);
    assertEquals(categorySubtype, testElement.categorySubtype);

    assertEquals(2, testElement.sites.length);
    assertEquals(
        prefsGeolocation.exceptions[contentType][2]!.origin,
        testElement.sites[0]!.origin);
    assertEquals(
        prefsGeolocation.exceptions[contentType][3]!.origin,
        testElement.sites[1]!.origin);
    await openActionMenu(0);
    assertMenu(['Allow', 'Edit', 'Remove']);

    assertFalse(testElement.$.category.hidden);
  });

  test('initial SESSION ONLY state is correct', async function() {
    const contentType = ContentSettingsTypes.COOKIES;
    const categorySubtype = ContentSetting.SESSION_ONLY;
    const prefsSessionOnly = createPrefsSessionOnly();
    setUpCategory(contentType, categorySubtype, prefsSessionOnly);
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);
    assertEquals(categorySubtype, testElement.categorySubtype);

    assertEquals(1, testElement.sites.length);
    assertEquals(
        prefsSessionOnly.exceptions[contentType][2]!.origin,
        testElement.sites[0]!.origin);

    await openActionMenu(0);
    assertMenu(['Allow', 'Block', 'Edit', 'Remove']);

    assertFalse(testElement.$.category.hidden);
  });

  test('initial INCOGNITO BLOCK state is correct', async function() {
    const contentType = ContentSettingsTypes.COOKIES;
    const categorySubtype = ContentSetting.BLOCK;
    const prefsIncognito = createPrefsIncognito();
    setUpCategory(contentType, categorySubtype, prefsIncognito);

    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);
    assertEquals(categorySubtype, testElement.categorySubtype);
    assertEquals(1, testElement.sites.length);
    assertEquals(
        prefsIncognito.exceptions[contentType][0]!.origin,
        testElement.sites[0]!.origin);

    await openActionMenu(0);
    // 'Clear on exit' is visible as this is not an incognito item.
    assertMenu(['Allow', 'Delete on exit', 'Edit', 'Remove']);

    // Select 'Remove' from menu.
    const remove = testElement.shadowRoot.querySelector<HTMLElement>('#reset');
    assertTrue(!!remove);
    remove.click();
    const args =
        await browserProxy.whenCalled('resetCategoryPermissionForPattern');
    assertEquals('http://foo.com', args[0]);
    assertEquals('', args[1]);
    assertEquals(contentType, args[2]);
    assertFalse(args[3]);  // Incognito.
  });

  test('initial INCOGNITO ALLOW state is correct', async function() {
    const contentType = ContentSettingsTypes.COOKIES;
    const categorySubtype = ContentSetting.ALLOW;
    const prefsIncognito = createPrefsIncognito();
    setUpCategory(contentType, categorySubtype, prefsIncognito);

    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);
    assertEquals(categorySubtype, testElement.categorySubtype);
    assertEquals(2, testElement.sites.length);
    assertEquals(
        prefsIncognito.exceptions[contentType][1]!.origin,
        testElement.sites[0]!.origin);
    assertEquals(
        prefsIncognito.exceptions[contentType][2]!.origin,
        testElement.sites[1]!.origin);

    await openActionMenu(0);
    // 'Clear on exit' is hidden for incognito items.
    assertMenu(['Block', 'Edit', 'Remove']);
    closeActionMenu();

    // Select 'Remove' from menu on 'foo.com'.
    await openActionMenu(1);
    const remove = testElement.shadowRoot.querySelector<HTMLElement>('#reset');
    assertTrue(!!remove);
    remove.click();
    const args =
        await browserProxy.whenCalled('resetCategoryPermissionForPattern');
    assertEquals('http://foo.com', args[0]);
    assertEquals('', args[1]);
    assertEquals(contentType, args[2]);
    assertTrue(args[3]);  // Incognito.
  });

  test('reset button works for read-only content types', async function() {
    testElement.readOnlyList = true;

    const contentType = ContentSettingsTypes.GEOLOCATION;
    const categorySubtype = ContentSetting.ALLOW;
    const prefsOneEnabled = createPrefsOneEnabled();
    setUpCategory(contentType, categorySubtype, prefsOneEnabled);
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);
    assertEquals(categorySubtype, testElement.categorySubtype);

    assertEquals(1, testElement.sites.length);
    assertEquals(
        prefsOneEnabled.exceptions[contentType][0]!.origin,
        testElement.sites[0]!.origin);

    const item = testElement.shadowRoot.querySelector('site-list-entry');
    assertTrue(!!item);

    assertFalse(isChildVisible(item, '#actionMenuButton'));
    const resetButton =
        item.shadowRoot.querySelector<HTMLElement>('#resetSite');
    assertTrue(!!resetButton);
    assertTrue(isVisible(resetButton));

    resetButton.click();
    const args =
        await browserProxy.whenCalled('resetCategoryPermissionForPattern');
    assertEquals('https://foo-allow.com:443', args[0]);
    assertEquals('', args[1]);
    assertEquals(contentType, args[2]);
  });

  test('edit action menu opens edit exception dialog', async function() {
    setUpCategory(
        ContentSettingsTypes.COOKIES, ContentSetting.SESSION_ONLY,
        createPrefsSessionOnly());

    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();  // Populates action menu.

    await openActionMenu(0);
    assertMenu(['Allow', 'Block', 'Edit', 'Remove']);
    const menu = testElement.shadowRoot.querySelector('cr-action-menu');
    assertTrue(!!menu);
    assertTrue(menu.open);
    const edit = testElement.shadowRoot.querySelector<HTMLElement>('#edit');
    assertTrue(!!edit);
    edit.click();
    await microtasksFinished();
    assertFalse(menu.open);
    assertTrue(!!testElement.shadowRoot.querySelector(
        'settings-edit-exception-dialog'));
  });

  test('edit dialog closes when incognito status changes', async function() {
    setUpCategory(
        ContentSettingsTypes.COOKIES, ContentSetting.BLOCK,
        createPrefsSessionOnly());

    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();  // Populates action menu.

    await openActionMenu(0);
    const edit = testElement.shadowRoot.querySelector<HTMLElement>('#edit');
    assertTrue(!!edit);
    edit.click();
    await microtasksFinished();

    const dialog =
        testElement.shadowRoot.querySelector('settings-edit-exception-dialog');
    assertTrue(!!dialog);
    const closeEventPromise = eventToPromise('close', dialog);
    browserProxy.setIncognito(true);

    await closeEventPromise;
    assertNull(
        testElement.shadowRoot.querySelector('settings-edit-exception-dialog'));
  });

  test('Block list open when Allow list is empty', async function() {
    // Prefs: One item in Block list, nothing in Allow list.
    const contentType = ContentSettingsTypes.GEOLOCATION;
    setUpCategory(contentType, ContentSetting.BLOCK, createPrefsOneDisabled());
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);

    assertFalse(testElement.$.category.hidden);
    assertNotEquals(0, testElement.$.listContainer.offsetHeight);
  });

  test('Block list open when Allow list is not empty', async function() {
    // Prefs: Items in both Block and Allow list.
    const contentType = ContentSettingsTypes.GEOLOCATION;
    setUpCategory(contentType, ContentSetting.BLOCK, createPrefsGeolocation());
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);

    assertFalse(testElement.$.category.hidden);
    assertNotEquals(0, testElement.$.listContainer.offsetHeight);
  });

  test('Allow list is always open (Block list empty)', async function() {
    // Prefs: One item in Allow list, nothing in Block list.
    const contentType = ContentSettingsTypes.GEOLOCATION;
    setUpCategory(contentType, ContentSetting.ALLOW, createPrefsOneEnabled());
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);

    assertFalse(testElement.$.category.hidden);
    assertNotEquals(0, testElement.$.listContainer.offsetHeight);
  });

  test('Allow list is always open (Block list non-empty)', async function() {
    // Prefs: Items in both Block and Allow list.
    const contentType = ContentSettingsTypes.GEOLOCATION;
    setUpCategory(contentType, ContentSetting.ALLOW, createPrefsGeolocation());
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    assertEquals(contentType, actualContentType);

    assertFalse(testElement.$.category.hidden);
    assertNotEquals(0, testElement.$.listContainer.offsetHeight);
  });

  test('Block list not hidden when empty', async function() {
    // Prefs: One item in Allow list, nothing in Block list.
    const contentType = ContentSettingsTypes.GEOLOCATION;
    setUpCategory(contentType, ContentSetting.BLOCK, createPrefsOneEnabled());
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    assertEquals(contentType, actualContentType);
    assertFalse(testElement.$.category.hidden);
  });

  test('Allow list not hidden when empty', async function() {
    // Prefs: One item in Block list, nothing in Allow list.
    const contentType = ContentSettingsTypes.GEOLOCATION;
    setUpCategory(contentType, ContentSetting.ALLOW, createPrefsOneDisabled());
    const actualContentType = await browserProxy.whenCalled('getExceptionList');
    assertEquals(contentType, actualContentType);
    assertFalse(testElement.$.category.hidden);
  });

  test('Mixed embeddingOrigin', async function() {
    setUpCategory(
        ContentSettingsTypes.IMAGES, ContentSetting.ALLOW,
        createPrefsMixedEmbeddingOrigin());
    await browserProxy.whenCalled('getExceptionList');
    // Required for firstItem to be found below.
    await microtasksFinished();
    // Validate that embeddingOrigin sites cannot be edited.
    const entries = testElement.shadowRoot.querySelectorAll('site-list-entry');
    assertEquals(2, entries.length);
    const firstItem = entries[0]!;
    assertFalse(isChildVisible(firstItem, '#actionMenuButton'));
    assertTrue(isChildVisible(firstItem, '#resetSite'));
    // Validate that non-embeddingOrigin sites can be edited.
    const secondItem = entries[1]!;
    assertTrue(isChildVisible(secondItem, '#actionMenuButton'));
    assertFalse(isChildVisible(secondItem, '#resetSite'));
  });

  test('Isolated Web Apps', async function() {
    const prefsIsolatedWebApp = createPrefsIsolatedWebApp();
    setUpCategory(
        ContentSettingsTypes.NOTIFICATIONS, ContentSetting.ALLOW,
        prefsIsolatedWebApp);
    await browserProxy.whenCalled('getExceptionList');

    // Required for firstItem to be found below.
    await microtasksFinished();

    // Validate that IWAs cannot be edited.
    const entries = testElement.shadowRoot.querySelectorAll('site-list-entry');
    assertEquals(2, entries.length);
    const firstItem = entries[0]!;
    assertFalse(isChildVisible(firstItem, '#actionMenuButton'));
    assertTrue(isChildVisible(firstItem, '#resetSite'));

    // Validate that IWA displays app name and not origin.
    const firstUrl =
        firstItem.shadowRoot.querySelector<HTMLElement>('.url-directionality');
    assertTrue(!!firstUrl);
    assertEquals(
        firstUrl.textContent.trim(),
        prefsIsolatedWebApp.exceptions.notifications[0]!.displayName);

    // Validate that non-IWAs can be edited.
    const secondItem = entries[1]!;
    assertTrue(isChildVisible(secondItem, '#actionMenuButton'));
    assertFalse(isChildVisible(secondItem, '#resetSite'));

    // Validate that non-IWA displays the displayName (in most cases same as
    // the origin).
    const secondUrl =
        secondItem.shadowRoot.querySelector<HTMLElement>('.url-directionality');
    assertTrue(!!secondUrl);
    assertEquals(
        secondUrl.textContent.trim(),
        prefsIsolatedWebApp.exceptions.notifications[1]!.displayName);
  });

  test('Mixed schemes (present and absent)', async function() {
    // Prefs: One item with scheme and one without.
    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
        createPrefsMixedSchemes());
    // No further checks needed. If this fails, it will hang the test.
    await browserProxy.whenCalled('getExceptionList');
  });

  test('Select menu item', async function() {
    // Test for error: "Cannot read property 'origin' of undefined".
    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
        createPrefsGeolocation());
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    await openActionMenu(0);
    const allow = testElement.shadowRoot.querySelector<HTMLElement>('#allow');
    assertTrue(!!allow);
    allow.click();
    await browserProxy.whenCalled('setCategoryPermissionForPattern');
  });

  test('Chrome Extension scheme', async function() {
    setUpCategory(
        ContentSettingsTypes.JAVASCRIPT, ContentSetting.BLOCK,
        createPrefsChromeExtension());
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();
    await openActionMenu(0);
    assertMenu(['Allow', 'Edit', 'Remove']);

    const allow = testElement.shadowRoot.querySelector<HTMLElement>('#allow');
    assertTrue(!!allow);
    allow.click();
    const args =
        await browserProxy.whenCalled('setCategoryPermissionForPattern');
    assertEquals(
        'chrome-extension://cfhgfbfpcbnnbibfphagcjmgjfjmojfa/', args[0]);
    assertEquals('', args[1]);
    assertEquals(ContentSettingsTypes.JAVASCRIPT, args[2]);
    assertEquals(ContentSetting.ALLOW, args[3]);
  });

  test(
      'show-tooltip event fires on entry show common tooltip',
      async function() {
        setUpCategory(
            ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
            createPrefsGeolocation());
        await browserProxy.whenCalled('getExceptionList');
        await microtasksFinished();
        const entry =
            testElement.$.listContainer.querySelector('site-list-entry');
        assertTrue(!!entry);
        const tooltip = testElement.$.tooltip;

        const testsParams = [
          ['a', testElement, new MouseEvent('mouseleave')],
          ['b', testElement, new MouseEvent('click')],
          ['c', testElement, new Event('blur')],
          ['d', tooltip, new MouseEvent('mouseenter')],
        ];
        for (const params of testsParams) {
          const text = params[0] as string;
          const eventTarget = params[1] as HTMLElement;
          const event = params[2] as MouseEvent;
          entry.fire('show-tooltip', {target: testElement, text});
          await microtasksFinished();
          assertFalse(tooltip.$.tooltip.hidden);
          assertEquals(text, tooltip.textContent.trim());
          eventTarget.dispatchEvent(event);
          await microtasksFinished();
          assertTrue(tooltip.$.tooltip.hidden);
        }
      });

  test(
      'Add site button is hidden for content settings that don\'t allow it',
      async function() {
        setUpCategory(
            ContentSettingsTypes.FILE_SYSTEM_WRITE, ContentSetting.ALLOW,
            createPrefsFileSystemWrite());
        await browserProxy.whenCalled('getExceptionList');
        await microtasksFinished();
        assertFalse(isVisible(testElement.$.addSite));
      });

  test('Reset the last entry moves focus', async function() {
    setUpCategory(
        ContentSettingsTypes.NOTIFICATIONS, ContentSetting.ALLOW,
        createPrefsOneEnabledNotification());
    await browserProxy.whenCalled('getExceptionList');

    await microtasksFinished();
    await openActionMenu(0);

    // Select 'Remove' from menu.
    const remove = testElement.shadowRoot.querySelector<HTMLElement>('#reset');
    assertTrue(!!remove);
    remove.click();
    await browserProxy.whenCalled('resetCategoryPermissionForPattern');
    await microtasksFinished();

    // Resetting the last element should move the focus to the list's header.
    assertEquals(
        testElement.$.listHeader, testElement.shadowRoot.activeElement);
  });

  test('Block the last allowed entry moves focus', async function() {
    setUpCategory(
        ContentSettingsTypes.NOTIFICATIONS, ContentSetting.ALLOW,
        createPrefsOneEnabledNotification());
    await browserProxy.whenCalled('getExceptionList');

    await microtasksFinished();
    await openActionMenu(0);

    // Select 'block' from menu.
    const block = testElement.shadowRoot.querySelector<HTMLElement>('#block');
    assertTrue(!!block);
    block.click();
    await browserProxy.whenCalled('setCategoryPermissionForPattern');
    await microtasksFinished();

    // Resetting the last element should move the focus to the list's header.
    assertEquals(
        testElement.$.listHeader, testElement.shadowRoot.activeElement);
  });

  test('Allow the last blocked entry moves focus', async function() {
    setUpCategory(
        ContentSettingsTypes.NOTIFICATIONS, ContentSetting.BLOCK,
        createPrefsOneDisabledNotification());
    await browserProxy.whenCalled('getExceptionList');

    await microtasksFinished();
    await openActionMenu(0);

    // Select 'allow' from menu.
    const allow = testElement.shadowRoot.querySelector<HTMLElement>('#allow');
    assertTrue(!!allow);
    allow.click();
    await browserProxy.whenCalled('setCategoryPermissionForPattern');
    await microtasksFinished();

    // Resetting the last element should move the focus to the list's header.
    assertEquals(
        testElement.$.listHeader, testElement.shadowRoot.activeElement);
  });

  test('Reset not the last entry focuses the next entry', async function() {
    setUpCategory(
        ContentSettingsTypes.NOTIFICATIONS, ContentSetting.ALLOW,
        createPrefsTwoEnabledNotification());
    await browserProxy.whenCalled('getExceptionList');

    await microtasksFinished();
    await openActionMenu(0);

    // Select 'Remove' from menu.
    const remove = testElement.shadowRoot.querySelector<HTMLElement>('#reset');
    assertTrue(!!remove);
    remove.click();
    await browserProxy.whenCalled('resetCategoryPermissionForPattern');
    await microtasksFinished();

    const firstListEntry =
        testElement.$.listContainer.querySelectorAll('site-list-entry')[0];
    assertTrue(!!firstListEntry);

    // Focus a site’s list entry.
    assertEquals(firstListEntry, testElement.shadowRoot.activeElement);
  });

  test(
      'Block not the last allowed entry focuses the next entry',
      async function() {
        setUpCategory(
            ContentSettingsTypes.NOTIFICATIONS, ContentSetting.ALLOW,
            createPrefsTwoEnabledNotification());
        await browserProxy.whenCalled('getExceptionList');

        await microtasksFinished();
        await openActionMenu(0);

        // Select 'block' from menu.
        const block =
            testElement.shadowRoot.querySelector<HTMLElement>('#block');
        assertTrue(!!block);
        block.click();
        await browserProxy.whenCalled('setCategoryPermissionForPattern');
        await microtasksFinished();

        const firstListEntry =
            testElement.$.listContainer.querySelectorAll('site-list-entry')[0];
        assertTrue(!!firstListEntry);

        // Focus a site’s list entry.
        assertEquals(firstListEntry, testElement.shadowRoot.activeElement);
      });

  test(
      'Allow not the last blocked entry focuses the next entry',
      async function() {
        setUpCategory(
            ContentSettingsTypes.NOTIFICATIONS, ContentSetting.BLOCK,
            createPrefsTwoDisabledNotification());
        await browserProxy.whenCalled('getExceptionList');

        await microtasksFinished();
        await openActionMenu(0);

        // Select 'allow' from menu.
        const allow =
            testElement.shadowRoot.querySelector<HTMLElement>('#allow');
        assertTrue(!!allow);
        allow.click();
        await browserProxy.whenCalled('setCategoryPermissionForPattern');
        await microtasksFinished();

        const firstListEntry =
            testElement.$.listContainer.querySelectorAll('site-list-entry')[0];
        assertTrue(!!firstListEntry);

        // Focus a site’s list entry.
        assertEquals(firstListEntry, testElement.shadowRoot.activeElement);
      });

  test('Reset the last Geolocation entry moves focus', async function() {
    testElement.readOnlyList = true;

    setUpCategory(
        ContentSettingsTypes.GEOLOCATION, ContentSetting.ALLOW,
        createPrefsOneEnabled());
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    const item = testElement.shadowRoot.querySelector('site-list-entry');
    assertTrue(!!item);

    const resetButton =
        item.shadowRoot.querySelector<HTMLElement>('#resetSite');
    assertTrue(!!resetButton);
    resetButton.click();
    await browserProxy.whenCalled('resetCategoryPermissionForPattern');
    await microtasksFinished();

    // Resetting the last element should move the focus to the list's header.
    assertEquals(
        testElement.$.listHeader, testElement.shadowRoot.activeElement);
  });

  test('Focusgroup attribute is set on list', function() {
    assertEquals(
        'listbox block', testElement.$.list.getAttribute('focusgroup'));
  });

  test('Clear on exit the last allowed entry moves focus', async function() {
    setUpCategory(
        ContentSettingsTypes.COOKIES, ContentSetting.ALLOW,
        createPrefsSessionOnly());
    await browserProxy.whenCalled('getExceptionList');

    await microtasksFinished();
    await openActionMenu(0);

    // Baseline: header should not be focused before selecting 'Clear on exit'.
    assertNotEquals(
        testElement.$.listHeader, testElement.shadowRoot.activeElement);

    // Select 'Clear on exit' from menu.
    const sessionOnly =
        testElement.shadowRoot.querySelector<HTMLElement>('#sessionOnly');
    assertTrue(sessionOnly !== null);
    assertTrue(isVisible(sessionOnly));
    sessionOnly.click();
    const args =
        await browserProxy.whenCalled('setCategoryPermissionForPattern');
    assertEquals(ContentSetting.SESSION_ONLY, args[3]);
    await microtasksFinished();

    // Moving the last element to session-only should move focus to the list's
    // header.
    assertEquals(
        testElement.$.listHeader, testElement.shadowRoot.activeElement);
  });
});

suite('SiteListSearchTests', function() {
  /** A site list element created before each test. */
  let testElement: SiteListElement;

  /** The mock proxy object to use during test. */
  let browserProxy: TestSiteSettingsBrowserProxy;

  // Initialize a site-list before each test.
  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('site-list');
    document.body.appendChild(testElement);
  });

  /**
   * Configures the test element for a particular category.
   */
  function setUpCategory(
      category: ContentSettingsTypes, subtype: ContentSetting,
      prefs: SiteSettingsPref) {
    browserProxy.setPrefs(prefs);
    testElement.categorySubtype = subtype;
    testElement.category = category;
  }

  test('no search lists all 1p and 3p allow exceptions', async function() {
    testElement.cookiesExceptionType = CookiesExceptionType.COMBINED;
    testElement.searchFilter = '';
    setUpCategory(
        ContentSettingsTypes.COOKIES, ContentSetting.ALLOW,
        createPrefsMixedCookiesExceptionTypes2());
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    // The mock data contains 4 allow exceptions.
    assertEquals(
        4,
        testElement.$.listContainer.querySelectorAll('site-list-entry').length);
  });

  test('search lists matching 1p and 3p allow exceptions', async function() {
    testElement.cookiesExceptionType = CookiesExceptionType.COMBINED;
    testElement.searchFilter = 'foo';
    setUpCategory(
        ContentSettingsTypes.COOKIES, ContentSetting.ALLOW,
        createPrefsMixedCookiesExceptionTypes2());
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    // The mock data contains 2 foo allow exceptions.
    assertEquals(
        2,
        testElement.$.listContainer.querySelectorAll('site-list-entry').length);
  });
});

suite('EditExceptionDialog', function() {
  let dialog: SettingsEditExceptionDialogElement;

  /**
   * The dialog tests don't call |getExceptionList| so the exception needs to
   * be processed as a |SiteException|.
   */
  let cookieException: SiteException;

  let browserProxy: TestSiteSettingsBrowserProxy;

  setup(function() {
    cookieException = {
      category: ContentSettingsTypes.COOKIES,
      embeddingOrigin: SITE_EXCEPTION_WILDCARD,
      isEmbargoed: false,
      incognito: false,
      setting: ContentSetting.BLOCK,
      enforcement: null,
      controlledBy: chrome.settingsPrivate.ControlledBy.USER_POLICY,
      displayName: 'foo.com',
      origin: 'foo.com',
      description: '',
    };

    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    dialog = document.createElement('settings-edit-exception-dialog');
    dialog.model = cookieException;
    document.body.appendChild(dialog);
  });

  teardown(function() {
    dialog.remove();
  });

  test('invalid input', async function() {
    const input = dialog.$.input;
    assertFalse(input.invalid);

    const actionButton = dialog.$.actionButton;
    assertTrue(!!actionButton);
    assertFalse(actionButton.disabled);

    // Simulate user input of whitespace only text.
    input.value = '  ';
    input.fire('input');
    await microtasksFinished();
    assertTrue(actionButton.disabled);
    assertTrue(input.invalid);

    // Simulate user input of invalid text.
    browserProxy.setIsPatternValidForType(false);
    const expectedPattern = '*';
    input.value = expectedPattern;
    input.fire('input');

    const [pattern, _category] =
        await browserProxy.whenCalled('isPatternValidForType');
    await microtasksFinished();
    assertEquals(expectedPattern, pattern);
    assertTrue(actionButton.disabled);
    assertTrue(input.invalid);
  });

  test('action button calls proxy', async function() {
    const input = dialog.$.input;
    // Simulate user edit.
    const newValue = input.value + ':1234';
    input.value = newValue;
    input.fire('input');
    await browserProxy.whenCalled('isPatternValidForType');
    await microtasksFinished();

    const actionButton = dialog.$.actionButton;
    assertTrue(!!actionButton);
    assertFalse(actionButton.disabled);

    actionButton.click();
    const args1 =
        await browserProxy.whenCalled('resetCategoryPermissionForPattern');
    assertEquals(cookieException.origin, args1[0]);
    assertEquals(cookieException.embeddingOrigin, args1[1]);
    assertEquals(ContentSettingsTypes.COOKIES, args1[2]);
    assertEquals(cookieException.incognito, args1[3]);

    const args2 =
        await browserProxy.whenCalled('setCategoryPermissionForPattern');
    assertEquals(newValue, args2[0]);
    assertEquals(SITE_EXCEPTION_WILDCARD, args2[1]);
    assertEquals(ContentSettingsTypes.COOKIES, args2[2]);
    assertEquals(cookieException.setting, args2[3]);
    assertEquals(cookieException.incognito, args2[4]);

    assertFalse(dialog.$.dialog.open);
  });
});

suite('AddExceptionDialog', function() {
  let dialog: AddSiteDialogElement;
  let browserProxy: TestSiteSettingsBrowserProxy;

  async function inputText(expectedPattern: string): Promise<void> {
    const actionButton = dialog.$.add;
    assertTrue(!!actionButton);
    assertTrue(actionButton.disabled);

    const input = dialog.shadowRoot.querySelector('cr-input');
    assertTrue(!!input);
    input.value = expectedPattern;
    await input.updateComplete;
    input.fire('input');

    const [pattern, _category] =
        await browserProxy.whenCalled('isPatternValidForType');
    assertEquals(expectedPattern, pattern);
    assertFalse(actionButton.disabled);
  }

  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    dialog = document.createElement('add-site-dialog');
    dialog.category = ContentSettingsTypes.GEOLOCATION;
    dialog.contentSetting = ContentSetting.ALLOW;
    dialog.hasIncognito = false;
    document.body.appendChild(dialog);
  });

  teardown(function() {
    dialog.remove();
  });

  test('incognito', async function() {
    dialog.hasIncognito = true;
    await microtasksFinished();
    assertFalse(dialog.$.incognito.checked);
    dialog.$.incognito.checked = true;
    // Changing the incognito status will reset the checkbox.
    dialog.hasIncognito = false;
    await microtasksFinished();
    assertFalse(dialog.$.incognito.checked);
  });

  test('invalid input', async function() {
    // Initially the action button should be disabled, but the error warning
    // should not be shown for an empty input.
    const input = dialog.shadowRoot.querySelector('cr-input');
    assertTrue(!!input);
    assertFalse(input.invalid);

    const actionButton = dialog.$.add;
    assertTrue(!!actionButton);
    assertTrue(actionButton.disabled);

    // Simulate user input of invalid text.
    browserProxy.setIsPatternValidForType(false);
    const expectedPattern = 'foobarbaz';
    input.value = expectedPattern;
    await input.updateComplete;
    input.fire('input');

    const [pattern, _category] =
        await browserProxy.whenCalled('isPatternValidForType');
    assertEquals(expectedPattern, pattern);
    assertTrue(actionButton.disabled);
    assertTrue(input.invalid);
  });

  test(
      'add cookie exception for combined cookie exception type',
      async function() {
        dialog.category = ContentSettingsTypes.COOKIES;
        dialog.cookiesExceptionType = CookiesExceptionType.COMBINED;

        // Enter a pattern and click the button.
        const expectedPattern = 'foo-bar.com';
        await inputText(expectedPattern);
        dialog.$.add.click();

        // The created exception has secondary pattern wildcard
        // (created site data cookie exception).
        const [primaryPattern, secondaryPattern] =
            await browserProxy.whenCalled('setCategoryPermissionForPattern');
        assertEquals(primaryPattern, expectedPattern);
        assertEquals(secondaryPattern, SITE_EXCEPTION_WILDCARD);
      });

  test('add third party cookie exception', async function() {
    dialog.category = ContentSettingsTypes.COOKIES;
    dialog.cookiesExceptionType = CookiesExceptionType.THIRD_PARTY;

    // Enter a pattern and click the button.
    const expectedPattern = 'foo-bar.com';
    await inputText(expectedPattern);
    dialog.$.add.click();

    // The created exception has primary pattern wildcard (third party
    // exception).
    const [primaryPattern, secondaryPattern] =
        await browserProxy.whenCalled('setCategoryPermissionForPattern');
    assertEquals(primaryPattern, SITE_EXCEPTION_WILDCARD);
    assertEquals(secondaryPattern, expectedPattern);
  });

  test('add site data cookie exception', async function() {
    dialog.category = ContentSettingsTypes.COOKIES;
    dialog.cookiesExceptionType = CookiesExceptionType.SITE_DATA;

    // Enter a pattern and click the button.
    const expectedPattern = 'foo-bar.com';
    await inputText(expectedPattern);
    dialog.$.add.click();

    // The created exception has secondary pattern wildcard (site data
    // exception).
    const [primaryPattern, secondaryPattern] =
        await browserProxy.whenCalled('setCategoryPermissionForPattern');
    assertEquals(primaryPattern, expectedPattern);
    assertEquals(secondaryPattern, SITE_EXCEPTION_WILDCARD);
  });
});

suite('SiteListFocus', function() {
  let testElement: SiteListElement;
  let browserProxy: TestSiteSettingsBrowserProxy;

  function createNotificationPrefs(origins: string[]): SiteSettingsPref {
    return createSiteSettingsPrefs([], [
      createContentSettingTypeToValuePair(
          ContentSettingsTypes.NOTIFICATIONS,
          origins.map(
              origin => createRawSiteException(origin, {embeddingOrigin: ''}))),
    ]);
  }

  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('site-list');
    testElement.searchFilter = '';
    document.body.appendChild(testElement);
  });

  teardown(function() {
    Router.getInstance().resetRouteForTesting();
  });

  test('Focus restored when item is deleted', async function() {
    browserProxy.setPrefs(createNotificationPrefs([
      'https://foo.com:443',
      'https://bar.com:443',
      'https://baz.com:443',
    ]));
    testElement.cookiesExceptionType = CookiesExceptionType.COMBINED;
    testElement.categorySubtype = ContentSetting.ALLOW;
    testElement.category = ContentSettingsTypes.NOTIFICATIONS;
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    // Case 1: Delete last item while focused.
    let siteListEntries =
        testElement.$.listContainer.querySelectorAll('site-list-entry');
    assertEquals(3, siteListEntries.length);
    let actionMenuButton =
        siteListEntries[2]!.shadowRoot.querySelector<HTMLElement>(
            '#actionMenuButton');
    assertTrue(!!actionMenuButton);
    actionMenuButton.focus();
    assertEquals(siteListEntries[2], testElement.shadowRoot.activeElement);
    assertEquals(
        actionMenuButton, siteListEntries[2]!.shadowRoot.activeElement);

    browserProxy.resetResolver('getExceptionList');
    browserProxy.setPrefs(createNotificationPrefs([
      'https://foo.com:443',
      'https://bar.com:443',
    ]));
    webUIListenerCallback(
        'contentSettingSitePermissionChanged',
        ContentSettingsTypes.NOTIFICATIONS);
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    siteListEntries =
        testElement.$.listContainer.querySelectorAll('site-list-entry');
    assertEquals(2, siteListEntries.length);
    assertEquals(siteListEntries[1], testElement.shadowRoot.activeElement);
    assertEquals(
        siteListEntries[1]!.shadowRoot.querySelector('#actionMenuButton'),
        siteListEntries[1]!.shadowRoot.activeElement);

    // Case 2: Delete first item while focused.
    actionMenuButton =
        siteListEntries[0]!.shadowRoot.querySelector<HTMLElement>(
            '#actionMenuButton');
    assertTrue(!!actionMenuButton);
    actionMenuButton.focus();
    assertEquals(siteListEntries[0], testElement.shadowRoot.activeElement);
    assertEquals(
        actionMenuButton, siteListEntries[0]!.shadowRoot.activeElement);

    browserProxy.resetResolver('getExceptionList');
    browserProxy.setPrefs(createNotificationPrefs([
      'https://bar.com:443',
    ]));
    webUIListenerCallback(
        'contentSettingSitePermissionChanged',
        ContentSettingsTypes.NOTIFICATIONS);
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    siteListEntries =
        testElement.$.listContainer.querySelectorAll('site-list-entry');
    assertEquals(1, siteListEntries.length);
    assertEquals(siteListEntries[0], testElement.shadowRoot.activeElement);
    assertEquals(
        siteListEntries[0]!.shadowRoot.querySelector('#actionMenuButton'),
        siteListEntries[0]!.shadowRoot.activeElement);

    // Case 3: Delete last remaining item while focused.
    browserProxy.resetResolver('getExceptionList');
    browserProxy.setPrefs(createNotificationPrefs([]));
    webUIListenerCallback(
        'contentSettingSitePermissionChanged',
        ContentSettingsTypes.NOTIFICATIONS);
    await browserProxy.whenCalled('getExceptionList');
    await microtasksFinished();

    siteListEntries =
        testElement.$.listContainer.querySelectorAll('site-list-entry');
    assertEquals(0, siteListEntries.length);
    assertNull(testElement.shadowRoot.activeElement);
  });
});
