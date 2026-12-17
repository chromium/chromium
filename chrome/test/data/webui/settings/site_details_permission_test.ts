// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-test/cr_elements/cr_policy_strings.js';

import {assertNotReachedCase} from 'chrome://resources/js/assert.js';
import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {SiteDetailsPermissionElement} from 'chrome://settings/lazy_load.js';
import {ChooserType, ContentSetting, ContentSettingsTypes, SiteSettingsBrowserProxyImpl, SiteSettingSource} from 'chrome://settings/lazy_load.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestSiteSettingsBrowserProxy} from './test_site_settings_browser_proxy.js';
import type {SiteSettingsPref} from './test_util.js';
import {createContentSettingTypeToValuePair, createDefaultContentSetting, createRawChooserException, createRawSiteException, createSiteSettingsPrefs} from './test_util.js';

/** @fileoverview Suite of tests for site-details. */
suite('SiteDetailsPermission', function() {
  /**
   * A site list element created before each test.
   */
  let testElement: SiteDetailsPermissionElement;

  /**
   * The mock proxy object to use during test.
   */
  let browserProxy: TestSiteSettingsBrowserProxy;

  /**
   * An example pref with only camera allowed.
   */
  let prefs: SiteSettingsPref;

  // Initialize a site-details-permission before each test.
  setup(function() {
    prefs = createSiteSettingsPrefs(
        [createContentSettingTypeToValuePair(
            ContentSettingsTypes.CAMERA, createDefaultContentSetting({
              setting: ContentSetting.ALLOW,
            }))],
        [createContentSettingTypeToValuePair(
            ContentSettingsTypes.CAMERA,
            [createRawSiteException('https://www.example.com')])]);

    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('site-details-permission');
    document.body.appendChild(testElement);
  });

  async function validatePermissionFlipWorks(
      origin: string, expectedContentSetting: ContentSetting) {
    browserProxy.resetResolver('setOriginPermissions');

    // Simulate permission change initiated by the user.
    testElement.$.permission.value = expectedContentSetting;
    testElement.$.permission.dispatchEvent(new CustomEvent('change'));

    const [site, category, setting] =
        await browserProxy.whenCalled('setOriginPermissions');
    assertEquals(origin, site);
    assertDeepEquals(testElement.category, category);
    assertEquals(expectedContentSetting, setting);
  }

  async function verifyDefaultOptionText(
      contentSetting: ContentSetting, contentType: ContentSettingsTypes,
      expectedOptionText: string) {
    browserProxy.resetResolver('getDefaultValueForContentType');
    const defaultPrefs = createSiteSettingsPrefs(
        [createContentSettingTypeToValuePair(
            contentType,
            createDefaultContentSetting({setting: contentSetting}))],
        []);
    browserProxy.setPrefs(defaultPrefs);

    const args = await browserProxy.whenCalled('getDefaultValueForContentType');
    assertEquals(contentType, args);
    await microtasksFinished();

    // The default option will always be the first in the menu.
    assertEquals(
        expectedOptionText, testElement.$.permission.options[0]!.text,
        'Default setting string should match prefs');
  }

  test('camera category', async function() {
    const origin = 'https://www.example.com';
    browserProxy.setPrefs(prefs);
    testElement.category = ContentSettingsTypes.CAMERA;
    testElement.label = 'Camera';
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: '',
      source: SiteSettingSource.PREFERENCE,
    });
    await microtasksFinished();

    assertTrue(isVisible(testElement.$.details));

    const header =
        testElement.$.details.querySelector<HTMLElement>('#permissionHeader')!;
    assertEquals(
        'Camera', header.innerText.trim(),
        'Widget should be labelled correctly');

    // Flip the permission and validate that prefs stay in sync.
    await validatePermissionFlipWorks(origin, ContentSetting.ALLOW);
    await validatePermissionFlipWorks(origin, ContentSetting.BLOCK);
    await validatePermissionFlipWorks(origin, ContentSetting.ALLOW);
    await validatePermissionFlipWorks(origin, ContentSetting.DEFAULT);
  });

  test('default string is correct', async function() {
    const origin = 'https://www.example.com';
    browserProxy.setPrefs(prefs);
    testElement.category = ContentSettingsTypes.CAMERA;
    testElement.label = 'Camera';
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: '',
      setting: ContentSetting.ALLOW,
      source: SiteSettingSource.PREFERENCE,
    });
    await microtasksFinished();

    await verifyDefaultOptionText(
        ContentSetting.ALLOW, ContentSettingsTypes.CAMERA, 'Allow (default)');
    await verifyDefaultOptionText(
        ContentSetting.BLOCK, ContentSettingsTypes.CAMERA, 'Block (default)');
    await verifyDefaultOptionText(
        ContentSetting.ASK, ContentSettingsTypes.CAMERA, 'Ask (default)');
  });

  test(
      'javascript optimizer category default string is correct',
      async function() {
        const origin = 'https://www.example.com';
        browserProxy.setPrefs(prefs);
        testElement.category = ContentSettingsTypes.JAVASCRIPT_OPTIMIZER;
        testElement.label = 'JavaScript Optimizer';
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: '',
          setting: ContentSetting.ALLOW,
          source: SiteSettingSource.PREFERENCE,
        });
        testElement.useBlockIfUnfamiliarLabelForDefault = true;
        await microtasksFinished();

        await verifyDefaultOptionText(
            ContentSetting.ALLOW, ContentSettingsTypes.JAVASCRIPT_OPTIMIZER,
            'Block if site is unfamiliar (default)');
        await verifyDefaultOptionText(
            ContentSetting.BLOCK, ContentSettingsTypes.JAVASCRIPT_OPTIMIZER,
            'Block if site is unfamiliar (default)');

        testElement.useBlockIfUnfamiliarLabelForDefault = false;
        await verifyDefaultOptionText(
            ContentSetting.ALLOW, ContentSettingsTypes.JAVASCRIPT_OPTIMIZER,
            'Allow (default)');
        await verifyDefaultOptionText(
            ContentSetting.BLOCK, ContentSettingsTypes.JAVASCRIPT_OPTIMIZER,
            'Block (default)');
      });

  test('info string is correct', async function() {
    const origin = 'https://www.example.com';
    testElement.category = ContentSettingsTypes.CAMERA;

    // Strings that should be shown for the permission sources that don't depend
    // on the ContentSetting value.
    const permissionSourcesNoSetting: Map<SiteSettingSource, string> = new Map([
      [SiteSettingSource.DEFAULT, ''],
      [SiteSettingSource.EMBARGO, 'Automatically blocked'],
      [SiteSettingSource.INSECURE_ORIGIN, 'Blocked to protect your privacy'],
      [
        SiteSettingSource.KILL_SWITCH,
        'Temporarily blocked to protect your security',
      ],
      [SiteSettingSource.PREFERENCE, ''],
    ]);

    for (const [source, str] of permissionSourcesNoSetting) {
      testElement.site = createRawSiteException(origin, {
        origin: origin,
        embeddingOrigin: origin,
        setting: ContentSetting.BLOCK,
        source,
      });
      await microtasksFinished();
      const defaultOption = source === SiteSettingSource.DEFAULT ?
          'Block (default)' :
          'Ask (default)';
      assertEquals(
          str +
              (str.length === 0 ? `${defaultOption}\nAllow\nBlock\nAsk` :
                                  `\n${defaultOption}\nAllow\nBlock\nAsk`),
          testElement.$.permissionItem.innerText.trim());
      assertEquals(
          str !== '',
          testElement.$.permissionItem.classList.contains('two-line'));

      if (source !== SiteSettingSource.DEFAULT &&
          source !== SiteSettingSource.PREFERENCE &&
          source !== SiteSettingSource.EMBARGO) {
        assertTrue(testElement.$.permission.disabled);
      } else {
        assertFalse(testElement.$.permission.disabled);
      }
    }

    // Permissions that have been set by extensions.
    const extensionSourceStrings: Map<ContentSetting, string> = new Map([
      [ContentSetting.ALLOW, 'Allowed by an extension'],
      [ContentSetting.BLOCK, 'Blocked by an extension'],
      [ContentSetting.ASK, 'Setting controlled by an extension'],
    ]);

    for (const [setting, str] of extensionSourceStrings) {
      testElement.site = createRawSiteException(origin, {
        origin: origin,
        embeddingOrigin: origin,
        setting,
        source: SiteSettingSource.EXTENSION,
      });
      await microtasksFinished();
      assertEquals(
          str + '\nAsk (default)\nAllow\nBlock\nAsk',
          testElement.$.permissionItem.innerText.trim());
      assertTrue(testElement.$.permissionItem.classList.contains('two-line'));
      assertTrue(testElement.$.permission.disabled);
      assertEquals(setting, testElement.$.permission.value);
    }

    // Permissions that have been set by enterprise policy.
    const policySourceStrings: Map<ContentSetting, string> = new Map([
      [ContentSetting.ALLOW, 'Allowed by your administrator'],
      [ContentSetting.ASK, 'Setting controlled by your administrator'],
      [ContentSetting.BLOCK, 'Blocked by your administrator'],
    ]);

    for (const [setting, str] of policySourceStrings) {
      testElement.site = createRawSiteException(origin, {
        origin: origin,
        embeddingOrigin: origin,
        setting,
        source: SiteSettingSource.POLICY,
      });
      await microtasksFinished();
      assertEquals(
          str + '\nAsk (default)\nAllow\nBlock\nAsk',
          testElement.$.permissionItem.innerText.trim());
      assertTrue(testElement.$.permissionItem.classList.contains('two-line'));
      assertTrue(testElement.$.permission.disabled);
      assertEquals(setting, testElement.$.permission.value);
    }

    // Finally, check if changing the source from a non-user-controlled setting
    // (policy) back to a user-controlled one re-enables the control.
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.ASK,
      source: SiteSettingSource.DEFAULT,
    });
    await microtasksFinished();
    assertEquals(
        'Ask (default)\nAllow\nBlock\nAsk',
        testElement.$.permissionItem.innerText.trim());
    assertFalse(testElement.$.permissionItem.classList.contains('two-line'));
    assertFalse(testElement.$.permission.disabled);
  });

  test('info string correct for ads', async function() {
    const origin = 'https://www.example.com';
    testElement.category = ContentSettingsTypes.ADS;
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.BLOCK,
      source: SiteSettingSource.ADS_FILTER_BLACKLIST,
    });
    await microtasksFinished();
    assertEquals(
        'Site shows intrusive or misleading ads' +
            '\nBlock (default)\nAllow\nBlock\nAsk',
        testElement.$.permissionItem.innerText.trim());
    assertTrue(testElement.$.permissionItem.classList.contains('two-line'));
    assertFalse(testElement.$.permission.disabled);

    // Check the string that shows when ads is blocked but not blacklisted.
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.BLOCK,
      source: SiteSettingSource.PREFERENCE,
    });
    await microtasksFinished();
    assertEquals(
        'Block if site shows intrusive or misleading ads' +
            '\nBlock (default)\nAllow\nBlock\nAsk',
        testElement.$.permissionItem.innerText.trim());
    assertTrue(testElement.$.permissionItem.classList.contains('two-line'));
    assertFalse(testElement.$.permission.disabled);

    // Ditto for default block settings.
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.BLOCK,
      source: SiteSettingSource.DEFAULT,
    });
    await microtasksFinished();
    assertEquals(
        'Block if site shows intrusive or misleading ads' +
            '\nBlock (default)\nAllow\nBlock\nAsk',
        testElement.$.permissionItem.innerText.trim());
    assertTrue(testElement.$.permissionItem.classList.contains('two-line'));
    assertFalse(testElement.$.permission.disabled);

    // Allowing ads for unblacklisted sites shows nothing.
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.ALLOW,
      source: SiteSettingSource.PREFERENCE,
    });
    await microtasksFinished();
    assertEquals(
        'Block (default)\nAllow\nBlock\nAsk',
        testElement.$.permissionItem.innerText.trim());
    assertFalse(testElement.$.permissionItem.classList.contains('two-line'));
    assertFalse(testElement.$.permission.disabled);
  });

  test('info string correct for allowlisted source', async function() {
    const origin = 'chrome://test';
    testElement.category = ContentSettingsTypes.NOTIFICATIONS;
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.ALLOW,
      source: SiteSettingSource.ALLOWLIST,
    });
    await microtasksFinished();
    assertEquals(
        'Allowlisted internally\nAsk (default)\nAllow\nBlock\nAsk',
        testElement.$.permissionItem.innerText.trim());
    assertTrue(testElement.$.permissionItem.classList.contains('two-line'));
    assertTrue(testElement.$.permission.disabled);
  });

  test('info string correct for system block', async function() {
    const origin = 'chrome://test';
    const categoryList = [
      ContentSettingsTypes.CAMERA,
      ContentSettingsTypes.MIC,
      ContentSettingsTypes.GEOLOCATION,
    ] as const;
    for (const category of categoryList) {
      for (const disabled of [true, false]) {
        testElement.category = category;
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ALLOW,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();

        const blockedPermissions = disabled ? [category] : [];
        webUIListenerCallback('osGlobalPermissionChanged', blockedPermissions);
        await microtasksFinished();

        const warningElement =
            testElement.$.permissionItem.querySelector<HTMLElement>(
                '#permissionSecondary');
        assertTrue(!!warningElement);
        if (!disabled) {
          assertFalse(isVisible(warningElement));
          return;
        }

        assertTrue(isVisible(warningElement));

        const sensor =
            (() => {
              switch (category) {
                case ContentSettingsTypes.CAMERA:
                  return 'camera';
                case ContentSettingsTypes.MIC:
                  return 'microphone';
                case ContentSettingsTypes.GEOLOCATION:
                  return 'location';
                default:
                  assertNotReachedCase(
                      category, `Unsupported category type: ${category}`);
              }
            })() as string;

        const variant = warningElement.innerHTML.includes('Chromium') ?
            'Chromium' :
            'Chrome';

        // Check the visible text of the warning.
        assertEquals(
            `To use your ${sensor}, give ${variant} access in system settings`,
            warningElement.textContent);

        const linkElement =
            testElement.$.permissionItem.querySelector<HTMLElement>(
                '#openSystemSettingsLink');
        assertTrue(!!linkElement);
        // Check that the link covers the right part of the warning.
        assertEquals('system settings', linkElement.innerHTML);
        // This is needed for the <a> to look like a link.
        assertEquals('#', linkElement.getAttribute('href'));
        // This is needed for accessibility. First letter if the sensor name is
        // capitalized.
        assertEquals(
            `System Settings: ${sensor.replace(/^\w/, (c) => c.toUpperCase())}`,
            linkElement.getAttribute('aria-label'));

        browserProxy.resetResolver('openSystemPermissionSettings');
        linkElement.click();
        const contentType =
            await browserProxy.whenCalled('openSystemPermissionSettings');
        assertEquals(category, contentType);
      }
    }
  });

  test('sound setting default string is correct', async function() {
    const origin = 'https://www.example.com';
    browserProxy.setPrefs(prefs);
    testElement.category = ContentSettingsTypes.SOUND;
    testElement.label = 'Sound';
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: '',
      setting: ContentSetting.ALLOW,
      source: SiteSettingSource.PREFERENCE,
    });
    await microtasksFinished();

    await verifyDefaultOptionText(
        ContentSetting.ALLOW, ContentSettingsTypes.SOUND, 'Allow (default)');
    await verifyDefaultOptionText(
        ContentSetting.BLOCK, ContentSettingsTypes.SOUND, 'Mute (default)');

    testElement.useAutomaticLabel = true;
    await verifyDefaultOptionText(
        ContentSetting.ALLOW, ContentSettingsTypes.SOUND,
        'Automatic (default)');
  });

  test('sound setting block string is correct', async function() {
    const origin = 'https://www.example.com';
    browserProxy.setPrefs(prefs);
    testElement.category = ContentSettingsTypes.SOUND;
    testElement.label = 'Sound';
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: '',
      setting: ContentSetting.ALLOW,
      source: SiteSettingSource.PREFERENCE,
    });

    const args = await browserProxy.whenCalled('getDefaultValueForContentType');

    // Check getDefaultValueForContentType was called for sound category.
    assertEquals(ContentSettingsTypes.SOUND, args);
    await microtasksFinished();

    // The block option will always be the third in the menu.
    assertEquals(
        'Mute', testElement.$.permission.options[2]!.text,
        'Block setting string should match prefs');
  });

  test('ASK can be chosen as a preference by users', async function() {
    const origin = 'https://www.example.com';
    testElement.category = ContentSettingsTypes.USB_DEVICES;
    testElement.label = 'USB';
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.ASK,
      source: SiteSettingSource.PREFERENCE,
    });
    await microtasksFinished();

    // In addition to the assertions below, the main goal of this test is to
    // ensure we do not hit any assertions when choosing ASK as a setting.
    assertEquals(testElement.$.permission.value, ContentSetting.ASK);
    assertFalse(testElement.$.permission.disabled);
    assertFalse(
        testElement.$.permission.querySelector<HTMLElement>('#ask')!.hidden);
  });

  test(
      'Bluetooth scanning: ASK/BLOCK can be chosen as a preference by users',
      async function() {
        const origin = 'https://www.example.com';
        testElement.category = ContentSettingsTypes.BLUETOOTH_SCANNING;
        testElement.label = 'Bluetooth-scanning';
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ASK,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();

        // In addition to the assertions below, the main goal of this test is to
        // ensure we do not hit any assertions when choosing ASK as a setting.
        assertEquals(testElement.$.permission.value, ContentSetting.ASK);
        assertFalse(testElement.$.permission.disabled);
        assertFalse(testElement.$.permission.querySelector<HTMLElement>(
                                                '#ask')!.hidden);

        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.BLOCK,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();

        // In addition to the assertions below, the main goal of this test is to
        // ensure we do not hit any assertions when choosing BLOCK as a setting.
        assertEquals(testElement.$.permission.value, ContentSetting.BLOCK);
        assertFalse(testElement.$.permission.disabled);
        assertFalse(
            testElement.$.permission.querySelector<HTMLElement>(
                                        '#block')!.hidden);
      });

  test(
      'File System Write: ASK/BLOCK can be chosen as a preference by users',
      async function() {
        const origin = 'https://www.example.com';
        testElement.category = ContentSettingsTypes.FILE_SYSTEM_WRITE;
        testElement.label = 'Save to original files';
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ASK,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();

        // In addition to the assertions below, the main goal of this test is to
        // ensure we do not hit any assertions when choosing ASK as a setting.
        assertEquals(testElement.$.permission.value, ContentSetting.ASK);
        assertFalse(testElement.$.permission.disabled);
        assertFalse(testElement.$.permission.querySelector<HTMLElement>(
                                                '#ask')!.hidden);

        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.BLOCK,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();

        // In addition to the assertions below, the main goal of this test is to
        // ensure we do not hit any assertions when choosing BLOCK as a setting.
        assertEquals(testElement.$.permission.value, ContentSetting.BLOCK);
        assertFalse(testElement.$.permission.disabled);
        assertFalse(
            testElement.$.permission.querySelector<HTMLElement>(
                                        '#block')!.hidden);
      });

  // <if expr="enable_smart_card">
  test(
      'Smart Card Readers: ASK/BLOCK can be chosen as a preference by users',
      async function() {
        const origin = 'https://www.example.com';
        testElement.category = ContentSettingsTypes.SMART_CARD_READERS;
        testElement.label = 'Smart card readers';
        testElement.site = createRawSiteException(origin, {
          origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ASK,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();

        // In addition to the assertions below, the main goal of this test is to
        // ensure we do not hit any assertions when choosing ASK as a setting.
        assertEquals(ContentSetting.ASK, testElement.$.permission.value);
        assertFalse(testElement.$.permission.disabled);
        assertFalse(testElement.$.permission.querySelector<HTMLElement>(
                                                '#ask')!.hidden);

        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.BLOCK,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();

        // In addition to the assertions below, the main goal of this test is to
        // ensure we do not hit any assertions when choosing BLOCK as a setting.
        assertEquals(ContentSetting.BLOCK, testElement.$.permission.value);
        assertFalse(testElement.$.permission.disabled);
        assertFalse(
            testElement.$.permission.querySelector<HTMLElement>(
                                        '#block')!.hidden);

        // ALLOW setting is not supported for this setting, it should not show.
        assertTrue(
            testElement.$.permission.querySelector<HTMLElement>(
                                        '#allow')!.hidden);
      });

  test('Chooser exceptions are shown for smart card readers', async function() {
    const origin =
        'isolated-app://anayaszofsyqapbofoli7ljxoxkp32qkothweire2o6t7xy6taz6oaacai/';
    const otherOrigin =
        'isolated-app://ajnpiorf3kprxsslcme5f2rkwfoxx24orkkudpf6roqxssxnjx7y4aacai/';

    const prefsSmartCard = createSiteSettingsPrefs(
        /*defaultsList=*/[], /*exceptionsList=*/[], /*chooserExceptionsList=*/[
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.SMART_CARD_READERS,
              [
                createRawChooserException(
                    ChooserType.SMART_CARD_READERS_DEVICES,
                    [createRawSiteException(origin)],
                    {displayName: 'Reader 1'}),
                createRawChooserException(
                    ChooserType.SMART_CARD_READERS_DEVICES,
                    [createRawSiteException(
                        origin, {source: SiteSettingSource.POLICY})],
                    {displayName: 'All readers'}),
                createRawChooserException(
                    ChooserType.SMART_CARD_READERS_DEVICES,
                    [createRawSiteException(otherOrigin)],
                    {displayName: 'Reader 2'}),
              ]),
        ]);
    browserProxy.setPrefs(prefsSmartCard);

    testElement.category = ContentSettingsTypes.SMART_CARD_READERS;
    testElement.chooserType = ChooserType.SMART_CARD_READERS_DEVICES;
    testElement.label = 'Smart card readers';
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.ASK,
      source: SiteSettingSource.PREFERENCE,
    });

    const chooserType =
        await browserProxy.whenCalled('getChooserExceptionList');
    assertEquals(ChooserType.SMART_CARD_READERS_DEVICES, chooserType);
    await microtasksFinished();

    // Ensure that only the chooser exceptions with the same origin are
    // rendered.
    const deviceEntries = testElement.shadowRoot.querySelectorAll(
        'site-details-permission-device-entry');

    assertEquals(2, deviceEntries.length);

    // The first device entry is a user granted exception.
    const firstDeviceDisplayName =
        deviceEntries[0]!.shadowRoot.querySelector('.url-directionality');
    assertTrue(!!firstDeviceDisplayName);
    assertEquals('Reader 1', firstDeviceDisplayName.textContent.trim());
    assertNull(
        deviceEntries[0]!.shadowRoot.querySelector('cr-policy-pref-indicator'));
    assertTrue(isVisible(deviceEntries[0]!.$.resetSite));

    // The second device entry is a policy granted exception.
    const secondDeviceDisplayName =
        deviceEntries[1]!.shadowRoot.querySelector('.url-directionality');
    assertTrue(!!secondDeviceDisplayName);
    assertEquals('All readers', secondDeviceDisplayName.textContent.trim());
    assertTrue(!!deviceEntries[1]!.shadowRoot.querySelector(
        'cr-policy-pref-indicator'));
    assertFalse(isVisible(deviceEntries[1]!.$.resetSite));
  });
  // </if>

  test('Chooser exceptions getChooserExceptionList API used', async function() {
    const origin = 'https://www.example.com';
    const otherOrigin = 'https://www.otherexample.com';

    const prefsUsb = createSiteSettingsPrefs(
        /*defaultsList=*/[], /*exceptionsList=*/[], /*chooserExceptionsList=*/[
          createContentSettingTypeToValuePair(
              ContentSettingsTypes.USB_DEVICES,
              [
                createRawChooserException(
                    ChooserType.USB_DEVICES, [createRawSiteException(origin)],
                    {displayName: 'Gadget'}),
                createRawChooserException(
                    ChooserType.USB_DEVICES,
                    [createRawSiteException(
                        origin, {source: SiteSettingSource.POLICY})],
                    {displayName: 'Gizmo'}),
                createRawChooserException(
                    ChooserType.USB_DEVICES,
                    [createRawSiteException(otherOrigin)],
                    {displayName: 'Widget'}),
              ]),
        ]);
    browserProxy.setPrefs(prefsUsb);

    testElement.category = ContentSettingsTypes.USB_DEVICES;
    testElement.chooserType = ChooserType.USB_DEVICES;
    testElement.label = 'USB';
    testElement.site = createRawSiteException(origin, {
      origin: origin,
      embeddingOrigin: origin,
      setting: ContentSetting.ASK,
      source: SiteSettingSource.PREFERENCE,
    });

    const chooserType =
        await browserProxy.whenCalled('getChooserExceptionList');
    assertEquals(ChooserType.USB_DEVICES, chooserType);
    await microtasksFinished();

    // Ensure that only the chooser exceptions with the same origin are
    // rendered.
    const deviceEntries = testElement.shadowRoot.querySelectorAll(
        'site-details-permission-device-entry');

    assertEquals(deviceEntries.length, 2);

    // The first device entry is a user granted exception.
    const firstDeviceDisplayName =
        deviceEntries[0]!.shadowRoot.querySelector('.url-directionality');
    assertTrue(!!firstDeviceDisplayName);
    assertEquals(firstDeviceDisplayName.textContent.trim(), 'Gadget');
    assertNull(
        deviceEntries[0]!.shadowRoot.querySelector('cr-policy-pref-indicator'));
    assertTrue(isVisible(deviceEntries[0]!.$.resetSite));

    // The second device entry is a policy granted exception.
    const secondDeviceDisplayName =
        deviceEntries[1]!.shadowRoot.querySelector('.url-directionality');
    assertTrue(!!secondDeviceDisplayName);
    assertEquals(secondDeviceDisplayName.textContent.trim(), 'Gizmo');
    assertTrue(!!deviceEntries[1]!.shadowRoot.querySelector(
        'cr-policy-pref-indicator'));
    assertFalse(isVisible(deviceEntries[1]!.$.resetSite));
  });

  test(
      'Chooser exceptions only incognito permission does not show device entry',
      async function() {
        const origin = 'https://www.example.com';

        const prefsUsb = createSiteSettingsPrefs(
            /*defaultsList=*/[], /*exceptionsList=*/[],
            /*chooserExceptionsList=*/[
              createContentSettingTypeToValuePair(
                  ContentSettingsTypes.USB_DEVICES,
                  [
                    createRawChooserException(
                        ChooserType.USB_DEVICES,
                        [createRawSiteException(origin, {incognito: true})],
                        {displayName: 'Gadget'}),
                  ]),
            ]);
        browserProxy.setPrefs(prefsUsb);

        testElement.category = ContentSettingsTypes.USB_DEVICES;
        testElement.chooserType = ChooserType.USB_DEVICES;
        testElement.label = 'USB';
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ASK,
          source: SiteSettingSource.PREFERENCE,
        });

        const chooserType =
            await browserProxy.whenCalled('getChooserExceptionList');
        await microtasksFinished();
        assertEquals(ChooserType.USB_DEVICES, chooserType);

        // Ensure that no any device entry as the chooser exception only has
        // incognito permission.
        const deviceEntries = testElement.shadowRoot.querySelectorAll(
            'site-details-permission-device-entry');

        assertEquals(deviceEntries.length, 0);
      });

  test(
      'Chooser exception origin with slash ending should still match',
      async function() {
        const origin = 'https://www.example.com';
        const originWithSlashEnding = 'https://www.example.com/';

        const prefsUsb = createSiteSettingsPrefs(
            /*defaultsList=*/[], /*exceptionsList=*/[],
            /*chooserExceptionsList=*/[
              createContentSettingTypeToValuePair(
                  ContentSettingsTypes.USB_DEVICES,
                  [
                    createRawChooserException(
                        ChooserType.USB_DEVICES,
                        [createRawSiteException(originWithSlashEnding)],
                        {displayName: 'Gadget'}),
                  ]),
            ]);
        browserProxy.setPrefs(prefsUsb);

        testElement.category = ContentSettingsTypes.USB_DEVICES;
        testElement.chooserType = ChooserType.USB_DEVICES;
        testElement.label = 'USB';
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ASK,
          source: SiteSettingSource.PREFERENCE,
        });

        const chooserType =
            await browserProxy.whenCalled('getChooserExceptionList');
        await microtasksFinished();
        assertEquals(ChooserType.USB_DEVICES, chooserType);

        // Ensure that the chooser exception site origin with slash ending
        // still shows up.
        const deviceEntries = testElement.shadowRoot.querySelectorAll(
            'site-details-permission-device-entry');
        assertEquals(deviceEntries.length, 1);
        const deviceDisplayName =
            deviceEntries[0]!.shadowRoot.querySelector('.url-directionality');
        assertTrue(!!deviceDisplayName);
        assertEquals(deviceDisplayName.textContent.trim(), 'Gadget');
        assertNull(
            deviceEntries[0]!.shadowRoot.querySelector(
                'cr-policy-pref-indicator'));
        assertTrue(isVisible(deviceEntries[0]!.$.resetSite));
      });

  test(
      'stale chooser exception response does not overwrite newer state',
      async function() {
        const origin = 'https://www.example.com';
        testElement.category = ContentSettingsTypes.USB_DEVICES;
        testElement.chooserType = ChooserType.USB_DEVICES;
        testElement.label = 'USB';

        let resolveFirstCall!: (value: typeof firstResponse) => void;
        const firstResponse = [
          createRawChooserException(
              ChooserType.USB_DEVICES, [createRawSiteException(origin)],
              {displayName: 'Stale Gadget'}),
        ];
        const secondResponse = [
          createRawChooserException(
              ChooserType.USB_DEVICES, [createRawSiteException(origin)],
              {displayName: 'Fresh Gizmo'}),
        ];

        let callCount = 0;
        browserProxy.getChooserExceptionList = (_chooserType: ChooserType) => {
          callCount++;
          if (callCount === 1) {
            return new Promise(resolve => {
              resolveFirstCall = resolve;
            });
          }
          return Promise.resolve(secondResponse);
        };

        // Trigger first load, then supersede it before it resolves.
        testElement.site = createRawSiteException(origin, {
          origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ASK,
          source: SiteSettingSource.DEFAULT,
        });
        await testElement.updateComplete;
        const waitPromise = testElement.waitForChooserExceptions();
        webUIListenerCallback(
            'contentSettingChooserPermissionChanged',
            ContentSettingsTypes.USB_DEVICES, ChooserType.USB_DEVICES);

        // Resolve stale first call; waitForChooserExceptions() must still
        // settle on the newer second call's result without being overwritten.
        resolveFirstCall(firstResponse);
        await waitPromise;
        await microtasksFinished();

        assertTrue(testElement.hasChooserExceptions());
        const deviceEntries = testElement.shadowRoot.querySelectorAll(
            'site-details-permission-device-entry');
        assertEquals(1, deviceEntries.length);
        assertEquals(
            'Fresh Gizmo',
            deviceEntries[0]!.shadowRoot.querySelector('.url-directionality')!
                .textContent.trim());
      });

  test(
      'aria-describedby references visible secondary description',
      async function() {
        const origin = 'https://www.example.com';
        testElement.category = ContentSettingsTypes.CAMERA;
        testElement.label = 'Camera';
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ALLOW,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();

        assertEquals(
            1,
            testElement.shadowRoot.querySelectorAll('#permissionSecondary')
                .length);
        assertEquals(
            1,
            testElement.shadowRoot.querySelectorAll('#permissionInfo').length);

        let warningElement = testElement.shadowRoot.querySelector<HTMLElement>(
            '#permissionSecondary');
        let infoElement = testElement.shadowRoot.querySelector<HTMLElement>(
            '#permissionInfo');
        assertTrue(warningElement !== null);
        assertTrue(infoElement !== null);
        assertFalse(isVisible(warningElement));
        assertFalse(isVisible(infoElement));
        assertEquals(
            '', testElement.$.permission.getAttribute('aria-describedby'));

        // Policy info string should be referenced by aria-describedby.
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.BLOCK,
          source: SiteSettingSource.POLICY,
        });
        await microtasksFinished();
        warningElement = testElement.shadowRoot.querySelector<HTMLElement>(
            '#permissionSecondary');
        infoElement = testElement.shadowRoot.querySelector<HTMLElement>(
            '#permissionInfo');
        assertTrue(warningElement !== null);
        assertTrue(infoElement !== null);
        assertFalse(isVisible(warningElement));
        assertTrue(isVisible(infoElement));
        assertEquals(
            'permissionInfo',
            testElement.$.permission.getAttribute('aria-describedby'));

        // When both OS block and policy apply, policy info takes precedence
        // and remains the aria-describedby target.
        webUIListenerCallback(
            'osGlobalPermissionChanged', [ContentSettingsTypes.CAMERA]);
        await microtasksFinished();
        assertFalse(isVisible(warningElement));
        assertTrue(isVisible(infoElement));
        assertEquals(
            'permissionInfo',
            testElement.$.permission.getAttribute('aria-describedby'));

        // When only OS block applies, the system permission warning is shown
        // and referenced by aria-describedby. Update site first so its async
        // getSystemDeniedPermissions() lookup resolves before dispatching the
        // OS permission block update.
        testElement.site = createRawSiteException(origin, {
          origin: origin,
          embeddingOrigin: origin,
          setting: ContentSetting.ALLOW,
          source: SiteSettingSource.PREFERENCE,
        });
        await microtasksFinished();
        webUIListenerCallback(
            'osGlobalPermissionChanged', [ContentSettingsTypes.CAMERA]);
        await microtasksFinished();
        warningElement = testElement.shadowRoot.querySelector<HTMLElement>(
            '#permissionSecondary');
        infoElement = testElement.shadowRoot.querySelector<HTMLElement>(
            '#permissionInfo');
        assertTrue(warningElement !== null);
        assertTrue(infoElement !== null);
        assertTrue(isVisible(warningElement));
        assertFalse(isVisible(infoElement));
        assertEquals(
            'permissionSecondary',
            testElement.$.permission.getAttribute('aria-describedby'));

        // Clearing the OS block removes the aria-describedby reference.
        webUIListenerCallback('osGlobalPermissionChanged', []);
        await microtasksFinished();
        assertFalse(isVisible(warningElement));
        assertFalse(isVisible(infoElement));
        assertEquals(
            '', testElement.$.permission.getAttribute('aria-describedby'));
      });
});
