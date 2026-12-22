// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {CrExpandButtonElement, SettingsSiteSettingsPageElement} from 'chrome://settings/lazy_load.js';
import {ContentSetting, ContentSettingsTypes, CookieControlsMode, defaultSettingLabel, SafetyHubBrowserProxyImpl, SafetyHubEvent, SettingsState, SiteSettingsBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import type {CrLinkRowElement, Route, SettingsToggleButtonElement} from 'chrome://settings/settings.js';
import {loadTimeData, PrefsBrowserProxy, PrefService, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isChildVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';
import {TestSafetyHubBrowserProxy} from './test_safety_hub_browser_proxy.js';
import {TestSiteSettingsBrowserProxy} from './test_site_settings_browser_proxy.js';
import {createContentSettingTypeToValuePair, createDefaultContentSetting, createSiteSettingsPrefs} from './test_util.js';

const redesignedPages: Route[] = [
  routes.SITE_SETTINGS_HANDLERS,
  routes.SITE_SETTINGS_NOTIFICATIONS,
  routes.SITE_SETTINGS_PDF_DOCUMENTS,
  routes.SITE_SETTINGS_PROTECTED_CONTENT,

  // TODO(crbug.com/40719916) After restructure add coverage for elements on
  // routes which depend on flags being enabled.
  // routes.SITE_SETTINGS_BLUETOOTH_SCANNING,
  // routes.SITE_SETTINGS_BLUETOOTH_DEVICES,
  // routes.SITE_SETTINGS_WINDOW_MANAGEMENT,

  // Doesn't contain toggle or radio buttons
  // routes.SITE_SETTINGS_AUTOMATIC_FULLSCREEN,
  // routes.SITE_SETTINGS_INSECURE_CONTENT,
  // routes.SITE_SETTINGS_ZOOM_LEVELS,
];

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: 'generated.notification',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: SettingsState.LOUD,
    },
    {
      key: 'generated.cookie_default_content_setting',
      type: chrome.settingsPrivate.PrefType.STRING,
      value: ContentSetting.ALLOW,
    },
    {
      key: 'generated.geolocation',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: SettingsState.LOUD,
    },
    {
      key: 'profile.cookie_controls_mode',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: CookieControlsMode.OFF,
    },
    {
      key: 'generated.third_party_cookie_blocking_setting',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: CookieControlsMode.OFF,
    },
    {
      key: 'safety_hub.unused_site_permissions_revocation.enabled',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: true,
    },
    {
      key: 'compose.proactive_nudge_enabled',
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: true,
    },
  ];
}

suite('SiteSettingsPage', function() {
  let page: SettingsSiteSettingsPageElement;

  async function setupPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    PrefService.resetInstanceForTesting();
    const prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    await PrefService.getInstance().whenInitialized();

    page = document.createElement('settings-site-settings-page');
    document.body.appendChild(page);
    await microtasksFinished();
  }

  setup(setupPage);

  teardown(function() {
    page.remove();
  });

  function getCookiesLinkRow() {
    const basicContentList = page.shadowRoot.querySelector('#basicContentList');
    assertTrue(!!basicContentList);
    const cookiesLinkRow =
        basicContentList.shadowRoot!.querySelector<CrLinkRowElement>(
            '#cookies');
    assertTrue(!!cookiesLinkRow);
    return cookiesLinkRow;
  }

  test('DefaultLabels', function() {
    assertEquals('a', defaultSettingLabel(ContentSetting.ALLOW, 'a', 'b'));
    assertEquals('b', defaultSettingLabel(ContentSetting.BLOCK, 'a', 'b'));
    assertEquals('a', defaultSettingLabel(ContentSetting.ALLOW, 'a', 'b', 'c'));
    assertEquals('b', defaultSettingLabel(ContentSetting.BLOCK, 'a', 'b', 'c'));
    assertEquals('c', defaultSettingLabel(ContentSetting.ASK, 'a', 'b', 'c'));
    assertEquals(
        'c',
        defaultSettingLabel(
            ContentSetting.SESSION_ONLY, 'a', 'b', undefined, 'c'));
    assertEquals(
        'c',
        defaultSettingLabel(ContentSetting.DEFAULT, 'a', 'b', undefined, 'c'));
  });

  test('CookiesLinkRowSublabel', async function() {
    const cookiesLinkRow = getCookiesLinkRow();
    assertEquals(routes.COOKIES.getIcon(), cookiesLinkRow.startIcon);

    await PrefService.getInstance().setPrefValue(
        'profile.cookie_controls_mode', CookieControlsMode.BLOCK_THIRD_PARTY);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('thirdPartyCookiesLinkRowSublabelDisabled'),
        cookiesLinkRow.subLabel);

    await PrefService.getInstance().setPrefValue(
        'profile.cookie_controls_mode', CookieControlsMode.INCOGNITO_ONLY);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('thirdPartyCookiesLinkRowSublabelEnabled'),
        cookiesLinkRow.subLabel);

    await PrefService.getInstance().setPrefValue(
        'profile.cookie_controls_mode', CookieControlsMode.OFF);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('thirdPartyCookiesLinkRowSublabelEnabled'),
        cookiesLinkRow.subLabel);
  });

  test('NotificationsLinkRowSublabel', async function() {
    const basicPermissionsList =
        page.shadowRoot.querySelector('#basicPermissionsList');
    assertTrue(!!basicPermissionsList);
    const notificationsLinkRow =
        basicPermissionsList.shadowRoot!.querySelector<CrLinkRowElement>(
            '#notifications')!;
    assertTrue(!!notificationsLinkRow);
    assertEquals(
        routes.SITE_SETTINGS_NOTIFICATIONS.getIcon(),
        notificationsLinkRow.startIcon);

    await PrefService.getInstance().setPrefValue(
        'generated.notification', SettingsState.CPSS);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('siteSettingsNotificationsAskCPSS'),
        notificationsLinkRow.subLabel);

    await PrefService.getInstance().setPrefValue(
        'generated.notification', SettingsState.QUIET);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('siteSettingsNotificationsAskQuiet'),
        notificationsLinkRow.subLabel);

    await PrefService.getInstance().setPrefValue(
        'generated.notification', SettingsState.LOUD);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('siteSettingsNotificationsAskLoud'),
        notificationsLinkRow.subLabel);
  });

  test('ProtectedContentRow', async function() {
    const expandButton =
        page.shadowRoot.querySelector<CrExpandButtonElement>('#expandContent');
    assertTrue(!!expandButton);
    expandButton.click();
    await microtasksFinished();
    assertTrue(
        isChildVisible(page.$.advancedContentList, '#protected-content'));
  });

  test('SiteDataLinkRowSublabel', async function() {
    const expandContent =
        page.shadowRoot.querySelector<HTMLElement>('#expandContent');
    assertTrue(!!expandContent);
    expandContent.click();
    await microtasksFinished();

    const siteDataLinkRow =
        page.$.advancedContentList.shadowRoot.querySelector<CrLinkRowElement>(
            '#site-data');
    assertTrue(!!siteDataLinkRow);
    assertEquals(
        routes.SITE_SETTINGS_SITE_DATA.getIcon(), siteDataLinkRow.startIcon);

    await PrefService.getInstance().setPrefValue(
        'generated.cookie_default_content_setting', ContentSetting.BLOCK);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('siteSettingsSiteDataBlockedSubLabel'),
        siteDataLinkRow.subLabel);

    await PrefService.getInstance().setPrefValue(
        'generated.cookie_default_content_setting',
        ContentSetting.SESSION_ONLY);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('siteSettingsSiteDataDeleteOnExitSubLabel'),
        siteDataLinkRow.subLabel);

    await PrefService.getInstance().setPrefValue(
        'generated.cookie_default_content_setting', ContentSetting.ALLOW);
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('siteSettingsSiteDataAllowedSubLabel'),
        siteDataLinkRow.subLabel);
  });

  test('StorageAccessLinkRow', function() {
    assertTrue(isChildVisible(
        page.shadowRoot.querySelector('#basicPermissionsList')!,
        '#storage-access'));
  });

  test('AutomaticFullscreenRow', async function() {
    const expandButton =
        page.shadowRoot.querySelector<CrExpandButtonElement>('#expandContent');
    assertTrue(!!expandButton);
    expandButton.click();
    await microtasksFinished();
    assertTrue(
        isChildVisible(page.$.advancedContentList, '#automatic-fullscreen'));
  });

  test('UnusedSitePermissionsControlToggleUpdatesPrefs', async function() {
    const unusedSitePermissionsRevocationToggle =
        page.shadowRoot.querySelector<SettingsToggleButtonElement>(
            '#unusedSitePermissionsRevocationToggle');
    assertTrue(!!unusedSitePermissionsRevocationToggle);

    unusedSitePermissionsRevocationToggle.click();
    await microtasksFinished();
    assertFalse(PrefService.getInstance()
                    .getPref<boolean>(
                        'safety_hub.unused_site_permissions_revocation.enabled')
                    .value);

    unusedSitePermissionsRevocationToggle.click();
    await microtasksFinished();
    assertTrue(PrefService.getInstance()
                   .getPref<boolean>(
                       'safety_hub.unused_site_permissions_revocation.enabled')
                   .value);
  });
});

const unusedSitePermissionMockData = [{
  origin: 'www.example.com',
  permissions: [ContentSettingsTypes.CAMERA],
  expiration: '13317004800000000',  // Represents 2023-01-01T00:00:00.
}];

suite('UnusedSitePermissionsReview', function() {
  let page: SettingsSiteSettingsPageElement;
  let safetyHubBrowserProxy: TestSafetyHubBrowserProxy;

  async function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    page = document.createElement('settings-site-settings-page');
    document.body.appendChild(page);
    await microtasksFinished();
  }

  setup(async function() {
    loadTimeData.overrideValues({
      isGuest: false,
    });
    safetyHubBrowserProxy = new TestSafetyHubBrowserProxy();
    SafetyHubBrowserProxyImpl.setInstance(safetyHubBrowserProxy);
    await createPage();
  });

  teardown(function() {
    loadTimeData.overrideValues({
      isGuest: false,
    });
  });

  test('VisibilityWithChangingPermissionList', async function() {
    // The element is not visible when there is nothing to review.
    assertFalse(isChildVisible(page, '#safetyHubModule'));

    // The element becomes visible if the list of permissions is no longer
    // empty.
    webUIListenerCallback(
        SafetyHubEvent.UNUSED_PERMISSIONS_MAYBE_CHANGED,
        unusedSitePermissionMockData);
    await microtasksFinished();
    assertTrue(isChildVisible(page, '#safetyHubModule'));

    // Once visible, it remains visible regardless of list length.
    webUIListenerCallback(SafetyHubEvent.UNUSED_PERMISSIONS_MAYBE_CHANGED, []);
    await microtasksFinished();
    assertTrue(isChildVisible(page, '#safetyHubModule'));

    webUIListenerCallback(
        SafetyHubEvent.UNUSED_PERMISSIONS_MAYBE_CHANGED,
        unusedSitePermissionMockData);
    await microtasksFinished();
    assertTrue(isChildVisible(page, '#safetyHubModule'));
  });

  test('Button Click', async function() {
    // The element becomes visible if the list of permissions isn't empty.
    webUIListenerCallback(
        SafetyHubEvent.UNUSED_PERMISSIONS_MAYBE_CHANGED,
        unusedSitePermissionMockData);
    await microtasksFinished();

    const safetyHubButton =
        page.shadowRoot.querySelector<HTMLElement>('#safetyHubButton');
    assertTrue(!!safetyHubButton);
    safetyHubButton.click();
    // Ensure the safety hub page is shown.
    assertEquals(routes.SAFETY_HUB, Router.getInstance().getCurrentRoute());
  });

  test('InvisibleWhenGuestMode', async function() {
    loadTimeData.overrideValues({
      isGuest: true,
    });
    safetyHubBrowserProxy.reset();
    await createPage();

    assertEquals(
        0,
        safetyHubBrowserProxy.getCallCount(
            'getRevokedUnusedSitePermissionsList'));

    // The element is not visible since it is guest mode.
    webUIListenerCallback(
        SafetyHubEvent.UNUSED_PERMISSIONS_MAYBE_CHANGED,
        unusedSitePermissionMockData);
    await microtasksFinished();
    assertFalse(isChildVisible(page, '#safetyHubModule'));
  });
});

// Isolated ContentSettingsVisibility test suite due to significantly higher
// execution time (10-20x factor) of that specific tests compare to other
// sub-tests.
suite('ContentSettingsVisibility', function() {
  let page: SettingsSiteSettingsPageElement;

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    PrefService.resetInstanceForTesting();
    const prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    await PrefService.getInstance().whenInitialized();

    page = document.createElement('settings-site-settings-page');
    document.body.appendChild(page);
    return microtasksFinished();
  });

  test('ContentSettingsVisibility', async function() {
    // Ensure pages are visited so that HTML components are stamped.
    redesignedPages.forEach(route => Router.getInstance().navigateTo(route));
    await microtasksFinished();

    // All redesigned pages will use `settings-category-default-radio-group`,
    // except
    //   1. protocol handlers,
    //   2. pdf documents,
    //   3. protected content (is in its own element),
    //   4. notifications (is in its own element)
    //   5. geolocation (is in its own element)
    const expectedPagesCount = redesignedPages.length - 4;

    assertEquals(
        page.shadowRoot
            .querySelectorAll('settings-category-default-radio-group')
            .length,
        expectedPagesCount);
  });
});

suite('SiteSettingsList', function() {
  let browserProxy: TestSiteSettingsBrowserProxy;

  setup(function() {
    loadTimeData.overrideValues({
      showAiPage: false,
      showComposeControl: false,
    });
    resetRouterForTesting();
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  test('SensorsIconChangesWithSetting', async function() {
    const categoryList = [{
      route: routes.SITE_SETTINGS_SENSORS,
      id: ContentSettingsTypes.SENSORS,
      label: 'siteSettingsSensors',
      enabledLabel: 'siteSettingsSensorsAllowed',
      disabledLabel: 'siteSettingsSensorsBlocked',
      askLabel: 'siteSettingsSensorsAsk',
    }];

    const listElement = document.createElement('settings-site-settings-list');
    listElement.categoryList = categoryList;
    document.body.appendChild(listElement);
    await microtasksFinished();

    const sensorsRow =
        listElement.shadowRoot.querySelector<CrLinkRowElement>('#sensors');
    assertTrue(!!sensorsRow);
    assertEquals('privacy:sensors', sensorsRow.startIcon);

    const askPrefs = createSiteSettingsPrefs(
        [createContentSettingTypeToValuePair(
            ContentSettingsTypes.SENSORS, createDefaultContentSetting({
              setting: ContentSetting.ASK,
            }))],
        [], []);
    browserProxy.setPrefs(askPrefs);
    await microtasksFinished();
    assertEquals('privacy:sensors-ask-custom', sensorsRow.startIcon);

    const blockPrefs = createSiteSettingsPrefs(
        [createContentSettingTypeToValuePair(
            ContentSettingsTypes.SENSORS, createDefaultContentSetting({
              setting: ContentSetting.BLOCK,
            }))],
        [], []);
    browserProxy.setPrefs(blockPrefs);
    await microtasksFinished();
    assertEquals('privacy:sensors-off', sensorsRow.startIcon);

    const allowPrefs = createSiteSettingsPrefs(
        [createContentSettingTypeToValuePair(
            ContentSettingsTypes.SENSORS, createDefaultContentSetting({
              setting: ContentSetting.ALLOW,
            }))],
        [], []);
    browserProxy.setPrefs(allowPrefs);
    await microtasksFinished();
    assertEquals('privacy:sensors', sensorsRow.startIcon);
  });

  test('OfferWritingHelpRowIcon', async function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      showComposeControl: true,
    });
    resetRouterForTesting();

    const listElement = document.createElement('settings-site-settings-list');
    listElement.categoryList = [{
      route: routes.OFFER_WRITING_HELP,
      id: ContentSettingsTypes.OFFER_WRITING_HELP,
      label: 'siteSettingsOfferWritingHelp',
    }];
    document.body.appendChild(listElement);
    await microtasksFinished();

    const row = listElement.shadowRoot.querySelector<CrLinkRowElement>(
        '#offer-writing-help');
    assertTrue(!!row);
    assertEquals('settings20:pen-spark', row.startIcon);
  });
});
