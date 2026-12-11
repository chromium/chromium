// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from 'chrome://resources/js/assert.js';
import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {isChromeOS} from 'chrome://resources/js/platform.js';
import type {SiteDetailsElement, SiteDetailsPermissionElement, WebsiteUsageBrowserProxy} from 'chrome://settings/lazy_load.js';
import {ChooserType, ContentSetting, ContentSettingsTypes, JavascriptOptimizerSetting, SiteSettingsBrowserProxyImpl, SiteSettingSource, WebsiteUsageBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import {loadTimeData, MetricsBrowserProxyImpl, PrefsBrowserProxy, PrefService, PrivacyElementInteractions, Router, routes} from 'chrome://settings/settings.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestBrowserProxy} from 'chrome://webui-test/test_browser_proxy.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';
import {TestSiteSettingsBrowserProxy} from './test_site_settings_browser_proxy.js';
import type {SiteSettingsPref} from './test_util.js';
import {createContentSettingTypeToValuePair, createRawChooserException, createRawSiteException, createSiteSettingsPrefs} from './test_util.js';

class TestWebsiteUsageBrowserProxy extends TestBrowserProxy implements
    WebsiteUsageBrowserProxy {
  constructor() {
    super(['clearUsage', 'fetchUsageTotal']);
  }

  fetchUsageTotal(host: string) {
    this.methodCalled('fetchUsageTotal', host);
  }

  clearUsage(origin: string) {
    this.methodCalled('clearUsage', origin);
  }
}

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: 'generated.javascript_optimizer',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: JavascriptOptimizerSetting.BLOCKED_FOR_UNFAMILIAR_SITES,
    },
  ];
}

/** Suite of tests for site-details. */
suite('SiteDetails', function() {
  /** A site list element created before each test. */
  let testElement: SiteDetailsElement;

  /** An example pref with 1 pref in each category. */
  let prefs: SiteSettingsPref;

  /** The mock site settings prefs proxy object to use during test. */
  let browserProxy: TestSiteSettingsBrowserProxy;

  let testMetricsBrowserProxy: TestMetricsBrowserProxy;

  /** The mock website usage proxy object to use during test. */
  let websiteUsageProxy: TestWebsiteUsageBrowserProxy;

  // Initialize a site-details before each test.
  //
  // It may also be required to add the ContentSettingsType in the constructor
  // in test_site_settings_prefs_browser_proxy.ts.
  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    PrefService.resetInstanceForTesting();
    const prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    await PrefService.getInstance().whenInitialized();

    loadTimeData.overrideValues({
      // <if expr="enable_smart_card">
      enableSmartCardReadersContentSetting: true,
      // </if>
      siteDetailsHighlightConfiguredPermissions: false,
    });
    prefs = createSiteSettingsPrefs(
        [],
        [
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.COOKIES,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.IMAGES,
              [createRawSiteException('https://foo.com:443', {
                source: SiteSettingSource.DEFAULT,
              })]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.JAVASCRIPT,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.JAVASCRIPT_OPTIMIZER,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.SOUND,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.POPUPS,
              [createRawSiteException('https://foo.com:443', {
                setting: ContentSetting.BLOCK,
                source: SiteSettingSource.DEFAULT,
              })]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.GEOLOCATION,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.NOTIFICATIONS,
              [createRawSiteException('https://foo.com:443', {
                setting: ContentSetting.ASK,
                source: SiteSettingSource.POLICY,
              })]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.MIC,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.CAMERA,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.AUTO_PICTURE_IN_PICTURE,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.AUTOMATIC_DOWNLOADS,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.BACKGROUND_SYNC,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.MIDI_DEVICES,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.PROTECTED_CONTENT,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.ADS,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.CLIPBOARD,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.SENSORS,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.PAYMENT_HANDLER,
              [createRawSiteException('https://foo.com:443')]),
          // <if expr="enable_smart_card">
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.SMART_CARD_READERS,
              [createRawSiteException('https://foo.com:443', {
                setting: ContentSetting.BLOCK,
              })]),
          // </if>
          // <if expr="is_chromeos">
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.WEB_PRINTING,
              [createRawSiteException('https://foo.com:443')]),
          // </if>
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.SERIAL_PORTS,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.BLUETOOTH_SCANNING,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.FILE_SYSTEM_WRITE,
              [createRawSiteException('https://foo.com:443', {
                setting: ContentSetting.BLOCK,
              })]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.MIXEDSCRIPT,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.FEDERATED_IDENTITY_API,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.HID_DEVICES,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.BLUETOOTH_DEVICES,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.AR,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.VR,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.WEB_APP_INSTALLATION,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.WINDOW_MANAGEMENT,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.LOCAL_FONTS,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.IDLE_DETECTION,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.AUTOMATIC_FULLSCREEN,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.CAPTURED_SURFACE_CONTROL,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.HAND_TRACKING,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.KEYBOARD_LOCK,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.POINTER_LOCK,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.LOCAL_NETWORK,
              [createRawSiteException('https://foo.com:443')]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.LOOPBACK_NETWORK,
              [createRawSiteException('https://foo.com:443')]),
        ],
        [
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.USB_DEVICES,
              [createRawChooserException(
                  ChooserType.USB_DEVICES,
                  [createRawSiteException('https://foo.com:443')])]),
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.BLUETOOTH_DEVICES,
              [createRawChooserException(
                  ChooserType.BLUETOOTH_DEVICES,
                  [createRawSiteException('https://foo.com:443')])]),
        ]);

    browserProxy = new TestSiteSettingsBrowserProxy();
    browserProxy.setPrefs(prefs);
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    testMetricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(testMetricsBrowserProxy);
    websiteUsageProxy = new TestWebsiteUsageBrowserProxy();
    WebsiteUsageBrowserProxyImpl.setInstance(websiteUsageProxy);
  });

  function createSiteDetails(origin: string) {
    const siteDetailsElement = document.createElement('site-details');
    document.body.appendChild(siteDetailsElement);
    Router.getInstance().navigateTo(
        routes.SITE_SETTINGS_SITE_DETAILS,
        new URLSearchParams('site=' + origin));
    return siteDetailsElement;
  }

  async function loadSiteDetails(origin: string) {
    testElement = createSiteDetails(origin);
    await browserProxy.whenCalled('isOriginValid');
    await browserProxy.whenCalled('getOriginPermissions');
    await microtasksFinished();
  }

  function getGroupedCategories():
      {configured: ContentSettingsTypes[], defaults: ContentSettingsTypes[]} {
    const configured: ContentSettingsTypes[] = [];
    const defaults: ContentSettingsTypes[] = [];
    let seenSeparator = false;
    for (const child of testElement.$.permissionsList.children) {
      if (child === testElement.$.permissionSeparator) {
        seenSeparator = true;
      } else if (child.tagName === 'SITE-DETAILS-PERMISSION') {
        const element = child as SiteDetailsPermissionElement;
        if (isVisible(element.$.details)) {
          assert(element.category);
          (seenSeparator ? defaults : configured).push(element.category);
        }
      }
    }
    return {configured, defaults};
  }

  function getPermissionElement(category: ContentSettingsTypes) {
    return Array
        .from(testElement.$.permissionsList.querySelectorAll(
            'site-details-permission'))
        .find(el => el.category === category);
  }

  function isBeforeSeparator(element: Element): boolean {
    return Boolean(
        element.compareDocumentPosition(testElement.$.permissionSeparator) &
        Node.DOCUMENT_POSITION_FOLLOWING);
  }

  function resetAllPermissionsToDefault(origin: string) {
    for (const type in prefs.exceptions) {
      prefs.exceptions[type as ContentSettingsTypes].forEach(exception => {
        exception.source = SiteSettingSource.DEFAULT;
      });
    }
    prefs.exceptions[ContentSettingsTypes.USB_DEVICES] = [
      createRawSiteException(origin, {
        setting: ContentSetting.ASK,
        source: SiteSettingSource.DEFAULT,
      }),
    ];
    for (const type in prefs.chooserExceptions) {
      prefs.chooserExceptions[type as ContentSettingsTypes] = [];
    }
  }

  test('usage heading shows properly', async function() {
    testElement = createSiteDetails('https://foo.com:443');
    await websiteUsageProxy.whenCalled('fetchUsageTotal');

    // When there's no usage, there should be a string that says so.
    assertEquals(
        '',
        testElement.shadowRoot.querySelector(
                                  '#storedData')!.textContent.trim());
    assertTrue(isVisible(testElement.$.noStorage));
    assertFalse(isVisible(testElement.$.storage));
    assertTrue(testElement.$.usage.textContent.includes('No usage data'));

    // If there is, check the correct amount of usage is specified.
    const usage = '1 KB';
    webUIListenerCallback(
        'usage-total-changed', 'https://foo.com:443', usage, '10 cookies');
    await microtasksFinished();
    assertFalse(isVisible(testElement.$.noStorage));
    assertTrue(isVisible(testElement.$.storage));
    assertTrue(testElement.$.usage.textContent.includes(usage));
  });

  test('storage gets trashed properly', async function() {
    const origin = 'https://foo.com:443';
    testElement = createSiteDetails(origin);

    const results = await Promise.all([
      browserProxy.whenCalled('getOriginPermissions'),
      websiteUsageProxy.whenCalled('fetchUsageTotal'),
    ]);

    const hostRequested = results[1];
    assertEquals('https://foo.com:443', hostRequested);
    webUIListenerCallback(
        'usage-total-changed', hostRequested, '1 KB', '10 cookies');
    await microtasksFinished();
    assertEquals(
        '1 KB',
        testElement.shadowRoot.querySelector(
                                  '#storedData')!.textContent.trim());
    assertFalse(isVisible(testElement.$.noStorage));
    assertTrue(isVisible(testElement.$.storage));

    testElement.shadowRoot
        .querySelector<HTMLElement>(
            '#confirmClearStorage .action-button')!.click();
    const originCleared = await websiteUsageProxy.whenCalled('clearUsage');
    assertEquals('https://foo.com/', originCleared);
  });

  test('cookies gets deleted properly', async function() {
    const origin = 'https://foo.com:443';
    testElement = createSiteDetails(origin);

    const results = await Promise.all([
      browserProxy.whenCalled('getOriginPermissions'),
      websiteUsageProxy.whenCalled('fetchUsageTotal'),
    ]);

    // Ensure the mock's methods were called and check usage was cleared
    // on clicking the trash button.
    const hostRequested = results[1];
    assertEquals('https://foo.com:443', hostRequested);
    webUIListenerCallback(
        'usage-total-changed', hostRequested, '1 KB', '10 cookies');
    await microtasksFinished();
    assertEquals(
        '10 cookies',
        testElement.shadowRoot.querySelector(
                                  '#numCookies')!.textContent.trim());
    assertFalse(isVisible(testElement.$.noStorage));
    assertTrue(isVisible(testElement.$.storage));

    testElement.shadowRoot
        .querySelector<HTMLElement>(
            '#confirmClearStorage .action-button')!.click();
    const originCleared = await websiteUsageProxy.whenCalled('clearUsage');

    assertEquals('https://foo.com/', originCleared);
    const metric =
        await testMetricsBrowserProxy.whenCalled('recordSettingsPageHistogram');

    assertEquals(PrivacyElementInteractions.SITE_DETAILS_CLEAR_DATA, metric);
  });

  test('correct pref settings are shown', async function() {
    testElement = createSiteDetails('https://foo.com:443');

    await browserProxy.whenCalled('isOriginValid');
    await browserProxy.whenCalled('getOriginPermissions');
    await microtasksFinished();

    const siteDetailsPermissions =
        testElement.shadowRoot.querySelectorAll('site-details-permission');
    siteDetailsPermissions.forEach((siteDetailsPermission) => {
      const category = siteDetailsPermission.category;
      assert(category);
      if (!isChromeOS && category === ContentSettingsTypes.PROTECTED_CONTENT) {
        return;
      }

      // Verify settings match the values specified in |prefs|.
      let expectedSetting = ContentSetting.ALLOW;
      let expectedSource = SiteSettingSource.PREFERENCE;
      let expectedMenuValue = ContentSetting.ALLOW;

      // For all the categories with non-user-set 'Allow' preferences,
      // update expected values.
      const categoriesWithNonUserSetAllow = [
        ContentSettingsTypes.NOTIFICATIONS,
        ContentSettingsTypes.JAVASCRIPT,
        ContentSettingsTypes.IMAGES,
        ContentSettingsTypes.POPUPS,
        ContentSettingsTypes.FILE_SYSTEM_WRITE,
        // <if expr="enable_smart_card">
        ContentSettingsTypes.SMART_CARD_READERS,
        // </if>
      ];

      if (categoriesWithNonUserSetAllow.includes(category)) {
        expectedSetting = prefs.exceptions[category][0]!.setting;
        expectedSource = prefs.exceptions[category][0]!.source;
        expectedMenuValue = expectedSource === SiteSettingSource.DEFAULT ?
            ContentSetting.DEFAULT :
            expectedSetting;
      }
      assert(siteDetailsPermission.site);
      assertEquals(expectedSetting, siteDetailsPermission.site.setting);
      assertEquals(expectedSource, siteDetailsPermission.site.source);
      assertEquals(expectedMenuValue, siteDetailsPermission.$.permission.value);
    });
  });

  test(
      'javascript optimizer pref sets use-block-if-unfamiliar-label-for-default property',
      async function() {
        await PrefService.getInstance().whenInitialized();
        const testCases = [
          JavascriptOptimizerSetting.BLOCKED_FOR_UNFAMILIAR_SITES,
          JavascriptOptimizerSetting.BLOCKED,
        ];

        for (const testCase of testCases) {
          PrefService.getInstance().setPrefValue(
              'generated.javascript_optimizer', testCase);
          testElement = createSiteDetails('https://foo.com:443');

          await browserProxy.whenCalled('isOriginValid');
          await browserProxy.whenCalled('getOriginPermissions');
          await microtasksFinished();

          const siteDetailsPermissions =
              testElement.shadowRoot.querySelectorAll(
                  'site-details-permission');
          const javascriptOptimizerPermission =
              Array.from(siteDetailsPermissions).find(siteDetailsPermission => {
                return siteDetailsPermission.category ===
                    ContentSettingsTypes.JAVASCRIPT_OPTIMIZER;
              });

          assertEquals(
              (testCase ===
               JavascriptOptimizerSetting.BLOCKED_FOR_UNFAMILIAR_SITES),
              javascriptOptimizerPermission!
                  .useBlockIfUnfamiliarLabelForDefault);

          testElement.remove();
          browserProxy.reset();
        }
      });

  test('categories can be hidden', async function() {
    // Only the categories in this list should be visible to the user.
    browserProxy.setCategoryList(
        [ContentSettingsTypes.NOTIFICATIONS, ContentSettingsTypes.GEOLOCATION]);
    testElement = createSiteDetails('https://foo.com:443');

    await browserProxy.whenCalled('isOriginValid');
    await browserProxy.whenCalled('getOriginPermissions');
    await microtasksFinished();

    testElement.shadowRoot.querySelectorAll('site-details-permission')
        .forEach((siteDetailsPermission) => {
          const shouldBeVisible = siteDetailsPermission.category ===
                  ContentSettingsTypes.NOTIFICATIONS ||
              siteDetailsPermission.category ===
                  ContentSettingsTypes.GEOLOCATION;
          assertEquals(
              shouldBeVisible, isVisible(siteDetailsPermission.$.details));
        });
  });

  test('show confirmation dialog on reset settings', async function() {
    const origin = 'https://foo.com:443';
    testElement = createSiteDetails(origin);

    // Check both cancelling and accepting the dialog closes it.
    ['cancel-button', 'action-button'].forEach(buttonType => {
      testElement.shadowRoot.querySelector<HTMLElement>(
                                '#resetSettingsButton')!.click();
      assertTrue(testElement.$.confirmResetSettings.open);
      const actionButtonList =
          testElement.shadowRoot.querySelectorAll<HTMLElement>(
              `#confirmResetSettings .${buttonType}`);
      assertEquals(1, actionButtonList.length);
      actionButtonList[0]!.click();
      assertFalse(testElement.$.confirmResetSettings.open);
    });

    // Accepting the dialog will make a call to setOriginPermissions.
    const args = await browserProxy.whenCalled('setOriginPermissions');
    assertEquals(origin, args[0]);
    assertDeepEquals(null, args[1]);
    assertEquals(ContentSetting.DEFAULT, args[2]);
  });

  test('show confirmation dialog on clear storage', function() {
    testElement = createSiteDetails('https://foo.com:443');

    // Check both cancelling and accepting the dialog closes it.
    ['cancel-button', 'action-button'].forEach(buttonType => {
      testElement.shadowRoot.querySelector<HTMLElement>(
                                '#usage cr-button')!.click();
      assertTrue(testElement.$.confirmClearStorage.open);
      const actionButtonList =
          testElement.shadowRoot.querySelectorAll<HTMLElement>(
              `#confirmClearStorage .${buttonType}`);
      assertEquals(1, actionButtonList.length);
      actionButtonList[0]!.click();
      assertFalse(testElement.$.confirmClearStorage.open);
    });
  });

  test('permissions update dynamically', async function() {
    const origin = 'https://foo.com:443';
    testElement = createSiteDetails(origin);

    const elems =
        testElement.shadowRoot.querySelectorAll('site-details-permission');
    const notificationPermission = Array.from(elems).find(
        elem => elem.category === ContentSettingsTypes.NOTIFICATIONS)!;

    // Wait for all the permissions to be populated initially.
    await browserProxy.whenCalled('isOriginValid');
    await browserProxy.whenCalled('getOriginPermissions');
    await microtasksFinished();

    // Make sure initial state is as expected.
    assert(notificationPermission.site);
    assertEquals(ContentSetting.ASK, notificationPermission.site.setting);
    assertEquals(SiteSettingSource.POLICY, notificationPermission.site.source);
    assertEquals(ContentSetting.ASK, notificationPermission.$.permission.value);

    // Set new prefs and make sure only that permission is updated.
    const newException = createRawSiteException(origin, {
      embeddingOrigin: origin,
      origin: origin,
      setting: ContentSetting.BLOCK,
      source: SiteSettingSource.DEFAULT,
    });
    browserProxy.resetResolver('getOriginPermissions');
    browserProxy.setSingleException(
        ContentSettingsTypes.NOTIFICATIONS, newException);
    const args = await browserProxy.whenCalled('getOriginPermissions');
    await microtasksFinished();

    // The notification pref was just updated, so make sure the call to
    // getOriginPermissions was to check notifications.
    assertTrue(args[1].includes(ContentSettingsTypes.NOTIFICATIONS));

    // Check |notificationPermission| now shows the new permission value.
    assert(notificationPermission.site);
    assertEquals(ContentSetting.BLOCK, notificationPermission.site.setting);
    assertEquals(SiteSettingSource.DEFAULT, notificationPermission.site.source);
    assertEquals(
        ContentSetting.DEFAULT, notificationPermission.$.permission.value);
  });

  test('invalid origins navigate back', async function() {
    const invalidUrl = 'invalid url';
    browserProxy.setIsOriginValid(false);

    Router.getInstance().navigateTo(routes.SITE_SETTINGS);

    const whenPopState = eventToPromise('popstate', window);
    testElement = createSiteDetails(invalidUrl);
    assertEquals(
        routes.SITE_SETTINGS_SITE_DETAILS.path,
        Router.getInstance().getCurrentRoute().path);

    const args = await browserProxy.whenCalled('isOriginValid');
    await whenPopState;
    assertEquals(invalidUrl, args);
    assertEquals(
        routes.SITE_SETTINGS.path, Router.getInstance().getCurrentRoute().path);
  });

  test('call fetch block autoplay status', async function() {
    const origin = 'https://foo.com:443';
    testElement = createSiteDetails(origin);
    await browserProxy.whenCalled('fetchBlockAutoplayStatus');
  });

  test(
      'clear data dialog warns about ad personalization data removal',
      function() {
        const origin = 'https://foo.com:443';
        testElement = createSiteDetails(origin);

        assertTrue(Boolean(testElement.shadowRoot.querySelector<HTMLElement>(
            '#confirmClearStorage #adPersonalization')));
      });

  test(
      'empty site navigates to parent for invalid site param',
      async function() {
        // Confirm that when attempting to load the page without a provided
        // site, the page is navigated away.
        const invalidUrl = '';
        browserProxy.setIsOriginValid(false);
        Router.getInstance().navigateTo(routes.SITE_SETTINGS_ALL);

        const whenPopState = eventToPromise('popstate', window);
        testElement = createSiteDetails(invalidUrl);
        assertEquals(
            routes.SITE_SETTINGS_SITE_DETAILS.path,
            Router.getInstance().getCurrentRoute().path);

        const args = await browserProxy.whenCalled('isOriginValid');
        await whenPopState;
        assertEquals(invalidUrl, args);
        assertEquals(
            routes.SITE_SETTINGS_ALL.path,
            Router.getInstance().getCurrentRoute().path);
      });

  test('sub app permission explanation', async function() {
    const isolatedAppOrigin = 'isolated-app://hubeit66v45f5a2n';
    const regularOrigin = 'https://foo.com:443';

    // Add exceptions for isolatedAppOrigin to prefs so that
    // getOriginPermissions doesn't assert.
    browserProxy.getCategoryListForTest(isolatedAppOrigin).forEach(category => {
      prefs.exceptions[category].push(createRawSiteException(isolatedAppOrigin));
    });

    browserProxy.setSubAppsPermissionExplanation({
      isSubApp: true,
      hasSubApps: false,
      appName: 'Sub App',
      parentAppName: 'Parent App',
      parentAppOrigin: 'isolated-app://hubeit66v45f5a2n',
    });

    testElement = createSiteDetails(isolatedAppOrigin);
    await browserProxy.whenCalled('getSubAppsPermissionExplanation');
    await microtasksFinished();

    const explanation = testElement.shadowRoot.querySelector<HTMLElement>(
        '#subAppsPermissionExplanation');
    assert(explanation);
    assertTrue(isVisible(explanation));
    const linkElement = explanation.querySelector('localized-link');
    assert(linkElement);

    // Should contain both app name and parent app name.
    assertTrue(linkElement.localizedString.includes('Sub App'));
    assertTrue(linkElement.localizedString.includes('Parent App'));

    browserProxy.resetResolver('getSubAppsPermissionExplanation');
    browserProxy.setSubAppsPermissionExplanation({
      isSubApp: false,
      hasSubApps: true,
      appName: 'Parent App',
    });

    // Navigate again with isolated app origin.
    Router.getInstance().navigateTo(
        routes.SITE_SETTINGS_SITE_DETAILS,
        new URLSearchParams('site=' + isolatedAppOrigin));

    await browserProxy.whenCalled('getSubAppsPermissionExplanation');
    await microtasksFinished();

    assertTrue(isVisible(explanation));
    assertTrue(linkElement.localizedString.includes('Parent App'));

    browserProxy.resetResolver('getSubAppsPermissionExplanation');
    browserProxy.setSubAppsPermissionExplanation({
      isSubApp: false,
      hasSubApps: false,
    });

    // Navigate with a regular origin
    Router.getInstance().navigateTo(
        routes.SITE_SETTINGS_SITE_DETAILS,
        new URLSearchParams('site=' + regularOrigin));

    await browserProxy.whenCalled('getSubAppsPermissionExplanation');
    await microtasksFinished();

    assertFalse(isVisible(explanation));
    assertEquals('', linkElement.localizedString);
  });

  test('sub app permission explanation link click', async function() {
    const subAppOrigin = 'isolated-app://sub-app';
    const parentAppOrigin = 'isolated-app://parent-app';

    // Add exceptions for subAppOrigin and parentAppOrigin to prefs so that
    // getOriginPermissions doesn't assert.
    browserProxy.getCategoryListForTest(subAppOrigin).forEach(category => {
      prefs.exceptions[category].push(createRawSiteException(subAppOrigin));
    });
    browserProxy.getCategoryListForTest(parentAppOrigin).forEach(category => {
      prefs.exceptions[category].push(createRawSiteException(parentAppOrigin));
    });

    browserProxy.setSubAppsPermissionExplanation({
      isSubApp: true,
      hasSubApps: false,
      appName: 'Sub App',
      parentAppName: 'Parent App',
      parentAppOrigin: parentAppOrigin,
    });

    testElement = createSiteDetails(subAppOrigin);
    await browserProxy.whenCalled('getSubAppsPermissionExplanation');
    await microtasksFinished();

    const explanation = testElement.shadowRoot.querySelector<HTMLElement>(
        '#subAppsPermissionExplanation');
    assert(explanation);
    assertTrue(isVisible(explanation));
    const linkElement = explanation.querySelector('localized-link');
    assert(linkElement);

    // Click the link and verify navigation.
    linkElement.fire('link-clicked');

    assertEquals(
        routes.SITE_SETTINGS_SITE_DETAILS.path,
        Router.getInstance().getCurrentRoute().path);
    assertEquals(
        parentAppOrigin,
        Router.getInstance().getQueryParameters().get('site'));
  });

  suite('HighlightConfiguredPermissions', function() {
    setup(function() {
      loadTimeData.overrideValues({
        siteDetailsHighlightConfiguredPermissions: true,
      });
    });

    test(
        'configured permissions grouped separately from default permissions',
        async function() {
          await loadSiteDetails('https://foo.com:443');

          assertFalse(testElement.$.permissionSeparator.hidden);

          const {configured, defaults} = getGroupedCategories();
          assertTrue(configured.includes(ContentSettingsTypes.NOTIFICATIONS));
          assertTrue(configured.includes(ContentSettingsTypes.GEOLOCATION));
          assertDeepEquals(
              [ContentSettingsTypes.IMAGES, ContentSettingsTypes.POPUPS],
              defaults);
        });

    test('all default permissions hides separator', async function() {
      const origin = 'https://foo.com:443';
      resetAllPermissionsToDefault(origin);
      browserProxy.setPrefs(prefs);
      await loadSiteDetails(origin);

      assertTrue(testElement.$.permissionSeparator.hidden);
      const {configured, defaults} = getGroupedCategories();
      assertEquals(0, configured.length);
      assertTrue(defaults.length > 0);
    });

    test('all configured permissions hides separator', async function() {
      for (const type in prefs.exceptions) {
        prefs.exceptions[type as ContentSettingsTypes].forEach(exception => {
          exception.source = SiteSettingSource.PREFERENCE;
        });
      }
      for (const type in prefs.chooserExceptions) {
        prefs.chooserExceptions[type as ContentSettingsTypes].forEach(
            chooser => {
              chooser.sites.forEach(exception => {
                exception.source = SiteSettingSource.PREFERENCE;
              });
            });
      }
      browserProxy.setPrefs(prefs);
      await loadSiteDetails('https://foo.com:443');

      assertTrue(testElement.$.permissionSeparator.hidden);
      const {configured, defaults} = getGroupedCategories();
      assertTrue(configured.length > 0);
      assertEquals(0, defaults.length);
    });

    test(
        'chooser exception with default guard setting groups as configured',
        async function() {
          const origin = 'https://foo.com:443';
          resetAllPermissionsToDefault(origin);
          // Real C++ HandleGetOriginPermissions returns DEFAULT source for the
          // USB guard setting when a USB device is granted via chooser context.
          prefs.chooserExceptions[ContentSettingsTypes.USB_DEVICES] = [
            createRawChooserException(
                ChooserType.USB_DEVICES, [createRawSiteException(origin)],
                {displayName: 'Test USB Device'}),
          ];
          browserProxy.setPrefs(prefs);
          await loadSiteDetails(origin);

          assertFalse(testElement.$.permissionSeparator.hidden);
          assertDeepEquals(
              [ContentSettingsTypes.USB_DEVICES],
              getGroupedCategories().configured);

          const usbElement =
              getPermissionElement(ContentSettingsTypes.USB_DEVICES);
          assertTrue(Boolean(usbElement));
          assertEquals(
              1,
              usbElement!.shadowRoot
                  .querySelectorAll('site-details-permission-device-entry')
                  .length);
        });

    test(
        'insecure origin and kill switch permissions group as default',
        async function() {
          const httpOrigin = 'http://foo.com:80';
          const categories = browserProxy.getCategoryListForTest(httpOrigin);
          categories.forEach(category => {
            let source = SiteSettingSource.DEFAULT;
            if (category === ContentSettingsTypes.GEOLOCATION ||
                category === ContentSettingsTypes.CAMERA ||
                category === ContentSettingsTypes.NOTIFICATIONS ||
                category === ContentSettingsTypes.WINDOW_MANAGEMENT) {
              source = SiteSettingSource.INSECURE_ORIGIN;
            } else if (category === ContentSettingsTypes.MIC) {
              source = SiteSettingSource.KILL_SWITCH;
            }
            prefs.exceptions[category].push(createRawSiteException(httpOrigin, {
              setting: ContentSetting.BLOCK,
              source,
            }));
          });
          browserProxy.setPrefs(prefs);
          await loadSiteDetails(httpOrigin);

          assertTrue(testElement.$.permissionSeparator.hidden);
          assertEquals(0, getGroupedCategories().configured.length);

          // Now configure POPUPS on the same HTTP origin and verify only POPUPS
          // moves above the separator on reload.
          const popupsException =
              prefs.exceptions[ContentSettingsTypes.POPUPS].find(
                  e => e.origin === httpOrigin)!;
          popupsException.setting = ContentSetting.ALLOW;
          popupsException.source = SiteSettingSource.PREFERENCE;
          browserProxy.setPrefs(prefs);

          testElement.remove();
          browserProxy.reset();
          await loadSiteDetails(httpOrigin);

          assertDeepEquals(
              [ContentSettingsTypes.POPUPS], getGroupedCategories().configured);
          assertFalse(testElement.$.permissionSeparator.hidden);
        });

    test(
        'permissions do not move between sections on dynamic update',
        async function() {
          const origin = 'https://foo.com:443';
          await loadSiteDetails(origin);

          // Initially NOTIFICATIONS has a configured value and POPUPS is
          // default.
          const defaultPopups =
              getPermissionElement(ContentSettingsTypes.POPUPS);
          const configuredNotifications =
              getPermissionElement(ContentSettingsTypes.NOTIFICATIONS);

          assertTrue(Boolean(defaultPopups));
          assertTrue(Boolean(configuredNotifications));
          assertFalse(isBeforeSeparator(defaultPopups!));
          assertTrue(isBeforeSeparator(configuredNotifications!));

          // Change POPUPS to have a configured value.
          browserProxy.resetResolver('getOriginPermissions');
          browserProxy.setSingleException(
              ContentSettingsTypes.POPUPS, createRawSiteException(origin, {
                setting: ContentSetting.ALLOW,
                source: SiteSettingSource.PREFERENCE,
              }));
          await browserProxy.whenCalled('getOriginPermissions');
          await microtasksFinished();

          // Verify POPUPS remains in the default section.
          assertFalse(isBeforeSeparator(defaultPopups!));
          assertEquals(
              SiteSettingSource.PREFERENCE, defaultPopups!.site!.source);

          // Change NOTIFICATIONS to the default value.
          browserProxy.resetResolver('getOriginPermissions');
          browserProxy.setSingleException(
              ContentSettingsTypes.NOTIFICATIONS,
              createRawSiteException(origin, {
                setting: ContentSetting.BLOCK,
                source: SiteSettingSource.DEFAULT,
              }));
          await browserProxy.whenCalled('getOriginPermissions');
          await microtasksFinished();

          // Verify NOTIFICATIONS remains in the configured section.
          assertTrue(isBeforeSeparator(configuredNotifications!));
          assertEquals(
              SiteSettingSource.DEFAULT, configuredNotifications!.site!.source);
        });

    test(
        'navigating between origins resets permission grouping correctly',
        async function() {
          const originA = 'https://foo.com:443';
          const originB = 'https://bar.com:443';

          const originACategories =
              browserProxy.getCategoryListForTest(originA);
          // Remove NOTIFICATIONS from origin B to test unsupported categories.
          const originBCategories = originACategories.filter(
              c => c !== ContentSettingsTypes.NOTIFICATIONS);

          originBCategories.forEach(category => {
            const source = category === ContentSettingsTypes.POPUPS ?
                SiteSettingSource.PREFERENCE :
                SiteSettingSource.DEFAULT;
            prefs.exceptions[category].push(
                createRawSiteException(originB, {source}));
          });
          browserProxy.setPrefs(prefs);

          browserProxy.getCategoryListForTest = (origin: string) => {
            return origin === originB ? originBCategories : originACategories;
          };

          // On origin A, NOTIFICATIONS is configured and POPUPS is default.
          await loadSiteDetails(originA);

          const notificationsElement =
              getPermissionElement(ContentSettingsTypes.NOTIFICATIONS);
          const popupsElement =
              getPermissionElement(ContentSettingsTypes.POPUPS);
          assertTrue(Boolean(notificationsElement));
          assertTrue(Boolean(popupsElement));

          assertTrue(isBeforeSeparator(notificationsElement!));
          assertFalse(isBeforeSeparator(popupsElement!));

          // On origin B, POPUPS is configured and NOTIFICATIONS is unsupported.
          browserProxy.resetResolver('isOriginValid');
          browserProxy.resetResolver('getOriginPermissions');
          Router.getInstance().navigateTo(
              routes.SITE_SETTINGS_SITE_DETAILS,
              new URLSearchParams('site=' + originB));
          await browserProxy.whenCalled('isOriginValid');
          await browserProxy.whenCalled('getOriginPermissions');
          await microtasksFinished();

          assertTrue(isBeforeSeparator(popupsElement!));
          assertFalse(isBeforeSeparator(notificationsElement!));
          assertDeepEquals(
              [ContentSettingsTypes.POPUPS], getGroupedCategories().configured);
          assertFalse(testElement.$.permissionSeparator.hidden);
        });

    test(
        'stale origin response does not overwrite grouping after navigation',
        async function() {
          const originA = 'https://foo.com:443';
          const originB = 'https://bar.com:443';

          // On origin A, NOTIFICATIONS is configured and POPUPS is default.
          // On origin B, only POPUPS is configured.
          const originBCategories =
              browserProxy.getCategoryListForTest(originB);
          originBCategories.forEach(category => {
            const source = category === ContentSettingsTypes.POPUPS ?
                SiteSettingSource.PREFERENCE :
                SiteSettingSource.DEFAULT;
            prefs.exceptions[category].push(
                createRawSiteException(originB, {source}));
          });
          browserProxy.setPrefs(prefs);

          // Hold origin A's getOriginPermissions response until after origin B
          // finishes loading.
          const originalGetOriginPermissions =
              browserProxy.getOriginPermissions.bind(browserProxy);
          let resolveOriginAPermissions!: () => void;
          const originAGate = new Promise<void>(resolve => {
            resolveOriginAPermissions = resolve;
          });
          browserProxy.getOriginPermissions =
              async (origin: string, contentTypes: ContentSettingsTypes[]) => {
            const result =
                await originalGetOriginPermissions(origin, contentTypes);
            if (origin === originA) {
              await originAGate;
            }
            return result;
          };

          // Start loading origin A, then navigate to origin B while origin A's
          // getOriginPermissions call is still in flight.
          testElement = createSiteDetails(originA);
          await browserProxy.whenCalled('getOriginPermissions');

          browserProxy.resetResolver('isOriginValid');
          browserProxy.resetResolver('getOriginPermissions');
          Router.getInstance().navigateTo(
              routes.SITE_SETTINGS_SITE_DETAILS,
              new URLSearchParams('site=' + originB));
          await browserProxy.whenCalled('isOriginValid');
          await browserProxy.whenCalled('getOriginPermissions');
          await microtasksFinished();

          assertDeepEquals(
              [ContentSettingsTypes.POPUPS], getGroupedCategories().configured);

          // Resolve the stale origin A response and verify groupPermissions_()
          // does not regroup permissions for the stale origin.
          resolveOriginAPermissions();
          await microtasksFinished();

          assertDeepEquals(
              [ContentSettingsTypes.POPUPS], getGroupedCategories().configured);
          assertFalse(testElement.$.permissionSeparator.hidden);
          const popupsElement =
              getPermissionElement(ContentSettingsTypes.POPUPS);
          const notificationsElement =
              getPermissionElement(ContentSettingsTypes.NOTIFICATIONS);
          assertTrue(Boolean(popupsElement));
          assertTrue(Boolean(notificationsElement));
          assertTrue(isBeforeSeparator(popupsElement!));
          assertFalse(isBeforeSeparator(notificationsElement!));
        });

    test(
        'one-time permission with default setting groups as default',
        async function() {
          const origin = 'https://foo.com:443';
          resetAllPermissionsToDefault(origin);
          // Real C++ GetContentSettingForOrigin returns PREFERENCE source with
          // DEFAULT setting for SessionModel::ONE_TIME grants.
          prefs.exceptions[ContentSettingsTypes.GEOLOCATION] = [
            createRawSiteException(origin, {
              setting: ContentSetting.DEFAULT,
              source: SiteSettingSource.PREFERENCE,
            }),
          ];
          browserProxy.setPrefs(prefs);
          await loadSiteDetails(origin);

          assertTrue(testElement.$.permissionSeparator.hidden);
          assertEquals(0, getGroupedCategories().configured.length);

          const geolocationElement =
              getPermissionElement(ContentSettingsTypes.GEOLOCATION);
          assertTrue(Boolean(geolocationElement));
          assertFalse(isBeforeSeparator(geolocationElement!));
          assertEquals(
              ContentSetting.DEFAULT, geolocationElement!.$.permission.value);
        });
  });

  test(
      'permissions are not grouped when feature flag is disabled',
      async function() {
        loadTimeData.overrideValues({
          siteDetailsHighlightConfiguredPermissions: false,
        });
        await loadSiteDetails('https://foo.com:443');

        assertTrue(testElement.$.permissionSeparator.hidden);
        const {configured, defaults} = getGroupedCategories();
        assertEquals(0, configured.length);
        assertTrue(defaults.includes(ContentSettingsTypes.NOTIFICATIONS));
        assertTrue(defaults.includes(ContentSettingsTypes.IMAGES));
        assertTrue(defaults.includes(ContentSettingsTypes.ADS));
        // Configured ADS stays after default IMAGES in DOM declaration order.
        assertTrue(
            defaults.indexOf(ContentSettingsTypes.IMAGES) <
            defaults.indexOf(ContentSettingsTypes.ADS));
      });
});
