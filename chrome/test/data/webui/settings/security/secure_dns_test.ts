// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Suite of tests for settings-secure-dns and
 * secure-dns-input.
 */

// clang-format off
import 'chrome://settings/lazy_load.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import type {CrCollapseElement, SecureDnsInputElement, SettingsSecureDnsElement, SettingsToggleButtonElement} from 'chrome://settings/lazy_load.js';
import {SecureDnsResolverType} from 'chrome://settings/lazy_load.js';
import type {ResolverOption} from 'chrome://settings/settings.js';
import {loadTimeData, PrefService, PrefsBrowserProxy, SecureDnsMode, SecureDnsUiManagementMode, SecurityPageBrowserProxyImpl} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestPrefsBrowserProxy} from '../test_prefs_browser_proxy.js';
import {TestSecurityPageBrowserProxy} from '../test_security_page_browser_proxy.js';

// clang-format on

suite('SettingsSecureDnsInput', function() {
  let testBrowserProxy: TestSecurityPageBrowserProxy;
  let testElement: SecureDnsInputElement;

  // Possible error messages
  const invalidFormat = 'invalid format description';
  const probeFail = 'probe fail description';

  const invalidEntry = 'invalid_entry';
  const validFailEntry = 'https://example.server/dns-query';
  const validSuccessEntry = 'https://example.server.another/dns-query';

  suiteSetup(function() {
    loadTimeData.overrideValues({
      secureDnsCustomFormatError: invalidFormat,
      secureDnsCustomConnectionError: probeFail,
    });
  });

  setup(async function() {
    testBrowserProxy = new TestSecurityPageBrowserProxy();
    SecurityPageBrowserProxyImpl.setInstance(testBrowserProxy);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('secure-dns-input');
    document.body.appendChild(testElement);
    await microtasksFinished();
    assertFalse(testElement.$.input.invalid);
    assertEquals('', testElement.value);
  });

  teardown(function() {
    testElement.remove();
  });

  test('SecureDnsInputEmpty', async function() {
    // Trigger validation on an empty input.
    testBrowserProxy.setIsValidConfigResult('', false);
    testElement.validate();
    assertEquals('', await testBrowserProxy.whenCalled('isValidConfig'));
    assertFalse(testElement.$.input.invalid);
  });

  test('SecureDnsInputValidFormatAndProbeFail', async function() {
    // Enter a valid server that fails the test query.
    testElement.value = validFailEntry;
    testBrowserProxy.setIsValidConfigResult(validFailEntry, true);
    testBrowserProxy.setProbeConfigResult(validFailEntry, false);
    testElement.validate();
    assertEquals(
        validFailEntry, await testBrowserProxy.whenCalled('isValidConfig'));
    assertEquals(
        validFailEntry, await testBrowserProxy.whenCalled('probeConfig'));
    await microtasksFinished();
    assertTrue(testElement.$.input.invalid);
    assertEquals(probeFail, testElement.$.input.firstFooter);
  });

  test('SecureDnsInputValidFormatAndProbeSuccess', async function() {
    // Enter a valid input and make the test query succeed.
    testElement.value = validSuccessEntry;
    testBrowserProxy.setIsValidConfigResult(validSuccessEntry, true);
    testBrowserProxy.setProbeConfigResult(validSuccessEntry, true);
    testElement.validate();
    assertEquals(
        validSuccessEntry, await testBrowserProxy.whenCalled('isValidConfig'));
    assertEquals(
        validSuccessEntry, await testBrowserProxy.whenCalled('probeConfig'));
    assertFalse(testElement.$.input.invalid);
  });

  test('SecureDnsInputInvalid', async function() {
    // Enter an invalid input and trigger validation.
    testElement.value = invalidEntry;
    testBrowserProxy.setIsValidConfigResult(invalidEntry, false);
    testElement.validate();
    assertEquals(
        invalidEntry, await testBrowserProxy.whenCalled('isValidConfig'));
    assertEquals(0, testBrowserProxy.getCallCount('probeConfig'));
    await microtasksFinished();
    assertTrue(testElement.$.input.invalid);
    assertEquals(invalidFormat, testElement.$.input.firstFooter);

    // Trigger an input event and check that the error clears.
    testElement.$.input.dispatchEvent(new CustomEvent('input'));
    await microtasksFinished();
    assertFalse(testElement.$.input.invalid);
    assertEquals(invalidEntry, testElement.value);
  });

  test('SecureDnsInputIgnoresStaleValidation', async function() {
    testBrowserProxy.setIsValidConfigResult(validSuccessEntry, true);
    const probeResolver = new PromiseResolver<boolean>();
    const probeCalled = new PromiseResolver<string>();
    testBrowserProxy.probeConfig = (entry: string) => {
      probeCalled.resolve(entry);
      return probeResolver.promise;
    };

    const emittedUpdates: Array<{isValid: boolean, text: string}> = [];
    testElement.addEventListener('value-update', (event: Event) => {
      emittedUpdates.push(
          (event as CustomEvent<{isValid: boolean, text: string}>).detail);
    });

    testElement.value = validSuccessEntry;
    const validatePromise = testElement.validate();
    assertEquals(validSuccessEntry, await probeCalled.promise);
    assertEquals(0, emittedUpdates.length);

    // Edit the value while the earlier probe is still pending.
    testElement.value = validFailEntry;
    probeResolver.resolve(true);
    await validatePromise;
    await microtasksFinished();

    assertEquals(0, emittedUpdates.length);
    assertFalse(testElement.$.input.invalid);
  });
});

suite('SettingsSecureDns', function() {
  let testBrowserProxy: TestSecurityPageBrowserProxy;
  let testElement: SettingsSecureDnsElement;
  let secureDnsToggle: SettingsToggleButtonElement;
  let prefsBrowserProxy: TestPrefsBrowserProxy;

  const resolverList: ResolverOption[] = [
    {name: 'Resolver 1', value: 'resolver', policy: ''},
  ];

  // Possible subtitle overrides.
  const defaultDescription = 'default description';
  const managedEnvironmentDescription =
      'disabled for managed environment description';
  const parentalControlDescription =
      'disabled for parental control description';

  function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
    return [
      {
        key: 'dns_over_https.mode',
        type: chrome.settingsPrivate.PrefType.STRING,
        value: SecureDnsMode.AUTOMATIC,
      },
      {
        key: 'dns_over_https.templates',
        type: chrome.settingsPrivate.PrefType.STRING,
        value: '',
      },
    ];
  }

  /**
   * Checks that the select menu is shown and the toggle is properly
   * configured for showing the configuration options.
   */
  function assertResolverSelectShown() {
    assertTrue(secureDnsToggle.checked);
    assertFalse(secureDnsToggle.$.control.disabled);
    assertFalse(testElement.$.resolverSelect.hidden);
  }

  suiteSetup(function() {
    loadTimeData.overrideValues({
      showSecureDnsSetting: true,
      secureDnsDescription: defaultDescription,
      secureDnsDisabledForManagedEnvironment: managedEnvironmentDescription,
      secureDnsDisabledForParentalControl: parentalControlDescription,
    });
  });

  setup(async function() {
    testBrowserProxy = new TestSecurityPageBrowserProxy();
    testBrowserProxy.setResolverList(resolverList);
    SecurityPageBrowserProxyImpl.setInstance(testBrowserProxy);

    prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    await PrefService.getInstance().whenInitialized();

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    testElement = document.createElement('settings-secure-dns');
    document.body.appendChild(testElement);

    await testBrowserProxy.whenCalled('getSecureDnsSetting');
    await microtasksFinished();

    secureDnsToggle = testElement.$.secureDnsToggle;
    assertTrue(isVisible(secureDnsToggle));

    assertResolverSelectShown();
    assertEquals(
        SecureDnsResolverType.AUTOMATIC, testElement.$.resolverSelect.value);
  });

  teardown(function() {
    testElement.remove();
  });

  function getResolverOptions(): CrCollapseElement {
    const options = testElement.shadowRoot.querySelector<CrCollapseElement>(
        '#resolverOptions');
    assertTrue(!!options);
    return options;
  }

  test('SecureDnsOff', async function() {
    webUIListenerCallback('secure-dns-setting-changed', {
      mode: SecureDnsMode.OFF,
      config: '',
      managementMode: SecureDnsUiManagementMode.NO_OVERRIDE,
      showOptions: false,
    });
    await microtasksFinished();
    assertFalse(secureDnsToggle.hasAttribute('checked'));
    assertFalse(secureDnsToggle.$.control.disabled);
    assertFalse(getResolverOptions().opened);
    assertEquals(
        'none',
        getComputedStyle(testElement.$.secureDnsInputContainer).display);
    assertEquals(defaultDescription, secureDnsToggle.subLabel);
    assertFalse(
        !!secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator'));
  });

  test('SecureDnsAutomatic', async function() {
    webUIListenerCallback('secure-dns-setting-changed', {
      mode: SecureDnsMode.AUTOMATIC,
      config: '',
      managementMode: SecureDnsUiManagementMode.NO_OVERRIDE,
      showOptions: true,
    });
    await microtasksFinished();
    assertResolverSelectShown();
    assertEquals(defaultDescription, secureDnsToggle.subLabel);
    assertFalse(
        !!secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator'));
    assertEquals(
        SecureDnsResolverType.AUTOMATIC, testElement.$.resolverSelect.value);
  });

  test('SecureDnsSecure', async function() {
    webUIListenerCallback('secure-dns-setting-changed', {
      mode: SecureDnsMode.SECURE,
      config: resolverList[0]!.value,
      managementMode: SecureDnsUiManagementMode.NO_OVERRIDE,
      showOptions: true,
    });
    await microtasksFinished();
    assertResolverSelectShown();
    assertEquals(defaultDescription, secureDnsToggle.subLabel);
    assertFalse(
        !!secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator'));
    assertEquals('0', testElement.$.resolverSelect.value);
  });

  test('SecureDnsManagedEnvironment', async function() {
    webUIListenerCallback('secure-dns-setting-changed', {
      mode: SecureDnsMode.OFF,
      config: '',
      managementMode: SecureDnsUiManagementMode.DISABLED_MANAGED,
      showOptions: false,
    });
    await microtasksFinished();
    assertFalse(secureDnsToggle.hasAttribute('checked'));
    assertTrue(secureDnsToggle.$.control.disabled);
    assertFalse(getResolverOptions().opened);
    assertEquals(managedEnvironmentDescription, secureDnsToggle.subLabel);
    assertTrue(
        !!secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator'));
    assertTrue(
        secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator')!
            .shadowRoot.querySelector('cr-tooltip-icon')!.hidden);
  });

  test('SecureDnsParentalControl', async function() {
    webUIListenerCallback('secure-dns-setting-changed', {
      mode: SecureDnsMode.OFF,
      config: '',
      managementMode: SecureDnsUiManagementMode.DISABLED_PARENTAL_CONTROLS,
      showOptions: false,
    });
    await microtasksFinished();
    assertFalse(secureDnsToggle.hasAttribute('checked'));
    assertTrue(secureDnsToggle.$.control.disabled);
    assertFalse(getResolverOptions().opened);
    assertEquals(parentalControlDescription, secureDnsToggle.subLabel);
    assertTrue(
        !!secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator'));
    assertTrue(
        secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator')!
            .shadowRoot.querySelector('cr-tooltip-icon')!.hidden);
  });

  test('SecureDnsManaged', async function() {
    prefsBrowserProxy.fakeApi.sendPrefChanges([{
      key: 'dns_over_https.mode',
      type: chrome.settingsPrivate.PrefType.STRING,
      value: SecureDnsMode.AUTOMATIC,
      enforcement: chrome.settingsPrivate.Enforcement.ENFORCED,
      controlledBy: chrome.settingsPrivate.ControlledBy.DEVICE_POLICY,
    }]);

    webUIListenerCallback('secure-dns-setting-changed', {
      mode: SecureDnsMode.AUTOMATIC,
      config: '',
      managementMode: SecureDnsUiManagementMode.NO_OVERRIDE,
      showOptions: false,
    });
    await microtasksFinished();
    assertTrue(secureDnsToggle.hasAttribute('checked'));
    assertTrue(secureDnsToggle.$.control.disabled);
    assertFalse(getResolverOptions().opened);
    assertEquals(defaultDescription, secureDnsToggle.subLabel);
    assertTrue(
        !!secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator'));
    assertFalse(
        secureDnsToggle.shadowRoot.querySelector('cr-policy-pref-indicator')!
            .shadowRoot.querySelector('cr-tooltip-icon')!.hidden);
  });

  test('StaleCustomProbeDoesNotOverrideToggleOff', async function() {
    const customEntry = 'https://example.server/dns-query';
    webUIListenerCallback('secure-dns-setting-changed', {
      mode: SecureDnsMode.SECURE,
      config: 'https://initial.server/dns-query',
      managementMode: SecureDnsUiManagementMode.NO_OVERRIDE,
      showOptions: true,
    });
    await microtasksFinished();
    assertTrue(secureDnsToggle.checked);
    assertEquals(
        SecureDnsResolverType.CUSTOM, testElement.$.resolverSelect.value);

    testBrowserProxy.setIsValidConfigResult(customEntry, true);
    const probeResolver = new PromiseResolver<boolean>();
    const probeCalled = new PromiseResolver<string>();
    testBrowserProxy.probeConfig = (entry: string) => {
      probeCalled.resolve(entry);
      return probeResolver.promise;
    };

    testElement.$.secureDnsInput.value = customEntry;
    const validatePromise = testElement.$.secureDnsInput.validate();
    assertEquals(customEntry, await probeCalled.promise);

    // Turn Secure DNS off before the pending probe finishes.
    secureDnsToggle.click();
    await microtasksFinished();
    assertFalse(secureDnsToggle.checked);
    assertEquals(
        SecureDnsMode.OFF,
        PrefService.getInstance().getPref('dns_over_https.mode').value);
    assertEquals(
        '',
        PrefService.getInstance().getPref('dns_over_https.templates').value);

    probeResolver.resolve(true);
    await validatePromise;
    await microtasksFinished();

    assertEquals(
        SecureDnsMode.OFF,
        PrefService.getInstance().getPref('dns_over_https.mode').value);
    assertEquals(
        '',
        PrefService.getInstance().getPref('dns_over_https.templates').value);
  });

  test('StaleCustomProbeDoesNotOverrideAutomatic', async function() {
    const customEntry = 'https://example.server/dns-query';
    webUIListenerCallback('secure-dns-setting-changed', {
      mode: SecureDnsMode.SECURE,
      config: 'https://initial.server/dns-query',
      managementMode: SecureDnsUiManagementMode.NO_OVERRIDE,
      showOptions: true,
    });
    await microtasksFinished();
    assertTrue(secureDnsToggle.checked);
    assertEquals(
        SecureDnsResolverType.CUSTOM, testElement.$.resolverSelect.value);

    testBrowserProxy.setIsValidConfigResult(customEntry, true);
    const probeResolver = new PromiseResolver<boolean>();
    const probeCalled = new PromiseResolver<string>();
    testBrowserProxy.probeConfig = (entry: string) => {
      probeCalled.resolve(entry);
      return probeResolver.promise;
    };

    testElement.$.secureDnsInput.value = customEntry;
    const validatePromise = testElement.$.secureDnsInput.validate();
    assertEquals(customEntry, await probeCalled.promise);

    // Switch back to Automatic before the pending probe finishes.
    testElement.$.resolverSelect.value = SecureDnsResolverType.AUTOMATIC;
    testElement.$.resolverSelect.dispatchEvent(new Event('change'));
    await microtasksFinished();
    assertEquals(
        SecureDnsMode.AUTOMATIC,
        PrefService.getInstance().getPref('dns_over_https.mode').value);
    assertEquals(
        '',
        PrefService.getInstance().getPref('dns_over_https.templates').value);

    probeResolver.resolve(true);
    await validatePromise;
    await microtasksFinished();

    assertEquals(
        SecureDnsMode.AUTOMATIC,
        PrefService.getInstance().getPref('dns_over_https.mode').value);
    assertEquals(
        '',
        PrefService.getInstance().getPref('dns_over_https.templates').value);
  });
});
