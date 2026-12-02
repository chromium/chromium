// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-test/cr_elements/cr_policy_strings.js';

import type {SiteDetailsPermissionDeviceEntryElement} from 'chrome://settings/lazy_load.js';
import {ChooserType, SiteSettingsBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestSiteSettingsBrowserProxy} from './test_site_settings_browser_proxy.js';
import {createChooserException, createSiteException} from './test_util.js';

/** @fileoverview Suite of tests for site-details-permission-device-entry. */
suite('SiteDetailsPermissionDeviceEntry', function() {
  /**
   * A site details permission device entry element created before each test.
   */
  let testElement: SiteDetailsPermissionDeviceEntryElement;

  /**
   * The mock proxy object to use during test.
   */
  let browserProxy: TestSiteSettingsBrowserProxy;

  // Initialize a site-details-permission-device-entry before each test.
  setup(function() {
    browserProxy = new TestSiteSettingsBrowserProxy();
    SiteSettingsBrowserProxyImpl.setInstance(browserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement =
        document.createElement('site-details-permission-device-entry');
    document.body.appendChild(testElement);
  });

  async function assertUserGranted(
      testElement: SiteDetailsPermissionDeviceEntryElement, origin: string,
      deviceName: string) {
    // The device display name is correct.
    const deviceDisplayName =
        testElement.shadowRoot.querySelector('.url-directionality');
    assertTrue(!!deviceDisplayName);
    assertEquals(deviceDisplayName.textContent.trim(), deviceName);

    // The reset button is not hidden.
    const resetButton = testElement.$.resetSite;
    assertTrue(isVisible(resetButton));
    // Click the reset button trigger resetChooserExceptionForSite.
    resetButton.click();
    const [chooserType, actualOrigin, exception] =
        await browserProxy.whenCalled('resetChooserExceptionForSite');
    assertEquals(ChooserType.HID_DEVICES, chooserType);
    assertEquals(origin, actualOrigin);
    assertDeepEquals({name: deviceName}, exception);

    // The policy enforced indicator is hidden.
    const policyIndicator =
        testElement.shadowRoot.querySelector('cr-policy-pref-indicator');
    assertNull(policyIndicator);
  }

  function assertPolicyGranted(
      testElement: SiteDetailsPermissionDeviceEntryElement,
      deviceName: string) {
    // The device display name is correct.
    const deviceDisplayName =
        testElement.shadowRoot.querySelector('.url-directionality');
    assertTrue(!!deviceDisplayName);
    assertEquals(deviceDisplayName.textContent.trim(), deviceName);

    // The reset button is hidden.
    assertFalse(isVisible(testElement.$.resetSite));

    // The policy enforced indicator is not hidden.
    const policyIndicator =
        testElement.shadowRoot.querySelector('cr-policy-pref-indicator');
    assertTrue(!!policyIndicator);
  }

  test('User granted chooser exception', async function() {
    testElement.exception = createChooserException(
        ChooserType.HID_DEVICES,
        [
          createSiteException('https://foo.com'),
        ],
        {displayName: 'Gadget', object: {name: 'Gadget'}});

    await microtasksFinished();

    await assertUserGranted(testElement, 'https://foo.com', 'Gadget');
  });

  test('Policy granted chooser exception', async function() {
    testElement.exception = createChooserException(
        ChooserType.HID_DEVICES, [createSiteException('https://foo.com', {
          enforcement: chrome.settingsPrivate.Enforcement.ENFORCED,
          controlledBy: chrome.settingsPrivate.ControlledBy.USER_POLICY,
        })],
        {displayName: 'Gadget', object: {name: 'Gadget'}});

    await microtasksFinished();

    assertPolicyGranted(testElement, 'Gadget');
  });

  test(
      'Chooser exception with both policy and user granted should show as ' +
          'if policy granted',
      async function() {
        testElement.exception = createChooserException(
            ChooserType.HID_DEVICES,
            [
              createSiteException('https://foo.com'),
              createSiteException('https://foo.com', {
                enforcement: chrome.settingsPrivate.Enforcement.ENFORCED,
                controlledBy: chrome.settingsPrivate.ControlledBy.USER_POLICY,
              }),
            ],
            {displayName: 'Gadget', object: {name: 'Gadget'}});

        await microtasksFinished();

        assertPolicyGranted(testElement, 'Gadget');
      });
});
