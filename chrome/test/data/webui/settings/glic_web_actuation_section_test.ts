// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/settings.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {CrCollapseElement} from 'chrome://settings/lazy_load.js';
import {AiPageActions} from 'chrome://settings/lazy_load.js';
import {GlicBrowserProxyImpl, loadTimeData, MetricsBrowserProxyImpl, OpenWindowProxyImpl, PrefService} from 'chrome://settings/settings.js';
import type {SettingsGlicWebActuationSectionElement, SettingsToggleButtonElement} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestGlicBrowserProxy} from './test_glic_browser_proxy.js';
import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';

interface CreateSectionOptions {
  disallowedByAdmin: boolean;
  visible: boolean;
  enabled: boolean;
  disabledForEnterprise: boolean;
}

suite('GlicWebActuationSection', function() {
  let element: SettingsGlicWebActuationSectionElement;
  let glicBrowserProxy: TestGlicBrowserProxy;
  let openWindowProxy: TestOpenWindowProxy;
  let metricsBrowserProxy: TestMetricsBrowserProxy;

  function $<T extends HTMLElement = HTMLElement>(id: string): T|null {
    return element.shadowRoot.querySelector<T>(`#${id}`);
  }

  function verifyUserAction(userAction: string) {
    const userActions = metricsBrowserProxy.getArgs('recordAction');
    assertEquals(1, userActions.length);
    assertTrue(userActions.includes(userAction));
    metricsBrowserProxy.reset();
  }

  async function createSection({
    disallowedByAdmin = false,
    visible = true,
    enabled = false,
    disabledForEnterprise = false,
  }: Partial<CreateSectionOptions> = {}) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isWebActuationDisabledForEnterprise: disabledForEnterprise,
    });
    metricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(metricsBrowserProxy);

    glicBrowserProxy = new TestGlicBrowserProxy();
    glicBrowserProxy.setWebActuationToggleVisibilityResponse(visible);
    glicBrowserProxy.setWebActuationEnabledResponse(enabled);
    GlicBrowserProxyImpl.setInstance(glicBrowserProxy);

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);

    element = document.createElement('settings-glic-web-actuation-section');
    element.disallowedByAdmin = disallowedByAdmin;
    document.body.appendChild(element);

    await Promise.all([
      glicBrowserProxy.whenCalled('getWebActuationToggleVisibility'),
      glicBrowserProxy.whenCalled('getWebActuationEnabled'),
    ]);
    await microtasksFinished();
    for (const collapse of element.shadowRoot.querySelectorAll('cr-collapse')) {
      collapse.noAnimation = true;
    }
  }

  suiteSetup(async function() {
    await PrefService.getInstance().whenInitialized();
  });

  teardown(function() {
    loadTimeData.overrideValues({
      isWebActuationDisabledForEnterprise: false,
    });
  });

  test('HiddenWhenNotVisible', async () => {
    await createSection({visible: false});
    assertTrue(element.hidden);
    assertFalse(isVisible(element));
    assertFalse(isVisible($('webActuationToggle')));
  });

  test('ConsumerBrandingAndMetrics', async () => {
    await createSection({visible: true});
    assertFalse(element.hidden);
    const toggle = $<SettingsToggleButtonElement>('webActuationToggle');
    const infoCard = $<CrCollapseElement>('webActuationInfoCollapse');
    assertTrue(!!toggle);
    assertTrue(!!infoCard);
    assertTrue(isVisible(toggle));

    const text = element.shadowRoot.textContent ?? '';
    assertTrue(text.includes(element.i18n('glicWebActuationToggleWhenOn1')));
    assertTrue(text.includes(element.i18n('glicWebActuationToggleConsider1')));

    const link = toggle.shadowRoot.querySelector('a');
    assertTrue(!!link);
    link.click();
    assertEquals(
        AiPageActions.GLIC_SHORTCUTS_WEB_ACTUATION_TOGGLE_LEARN_MORE_CLICKED,
        await metricsBrowserProxy.whenCalled('recordAction'));
    assertEquals(
        element.i18n('glicWebActuationToggleLearnMoreUrl'),
        await openWindowProxy.whenCalled('openUrl'));
    metricsBrowserProxy.reset();

    toggle.$.control.click();
    await microtasksFinished();
    assertTrue(toggle.checked);
    assertTrue(infoCard.opened);
    assertTrue(await glicBrowserProxy.whenCalled('setWebActuationEnabled'));
    verifyUserAction('Glic.Settings.WebActuation.Enabled');
    glicBrowserProxy.resetResolver('setWebActuationEnabled');

    toggle.$.control.click();
    await microtasksFinished();
    assertFalse(toggle.checked);
    assertFalse(infoCard.opened);
    assertFalse(await glicBrowserProxy.whenCalled('setWebActuationEnabled'));
    verifyUserAction('Glic.Settings.WebActuation.Disabled');
  });

  test('DisallowedByAdminShowsDisabledToggle', async () => {
    await createSection({disallowedByAdmin: true});
    const disabledToggle =
        $<SettingsToggleButtonElement>('webActuationToggleDisabled');
    assertTrue(!!disabledToggle);
    assertTrue(isVisible(disabledToggle));
    assertTrue(disabledToggle.disabled);
    assertFalse(!!$('webActuationToggle'));
  });

  test('WebUiListenersUpdateVisibilityEnabledAndEnterpriseLock', async () => {
    await createSection({visible: false});
    assertTrue(element.hidden);
    assertFalse(isVisible(element));

    webUIListenerCallback('glic-web-actuation-toggle-visibility-changed', true);
    await microtasksFinished();
    assertFalse(element.hidden);
    assertTrue(isVisible(element));

    webUIListenerCallback('glic-web-actuation-enabled-changed', true);
    await microtasksFinished();
    let toggle = $<SettingsToggleButtonElement>('webActuationToggle');
    const infoCard = $<CrCollapseElement>('webActuationInfoCollapse');
    assertTrue(!!toggle);
    assertTrue(!!infoCard);
    assertTrue(toggle.checked);
    assertTrue(infoCard.opened);

    webUIListenerCallback(
        'glic-web-actuation-disabled-for-enterprise-changed', true);
    await microtasksFinished();
    toggle = $<SettingsToggleButtonElement>('webActuationToggle');
    assertTrue(!!toggle);
    assertTrue(toggle.disabled);
    assertFalse(toggle.checked);
    assertTrue(!!toggle.pref);
    assertEquals(
        chrome.settingsPrivate.Enforcement.ENFORCED, toggle.pref.enforcement);
    assertFalse(infoCard.opened);

    // Pref updates while disabled for enterprise must not open the collapse.
    webUIListenerCallback('glic-web-actuation-enabled-changed', false);
    await microtasksFinished();
    assertFalse(infoCard.opened);
    webUIListenerCallback('glic-web-actuation-enabled-changed', true);
    await microtasksFinished();
    assertFalse(infoCard.opened);

    webUIListenerCallback(
        'glic-web-actuation-disabled-for-enterprise-changed', false);
    await microtasksFinished();
    toggle = $<SettingsToggleButtonElement>('webActuationToggle');
    assertTrue(!!toggle);
    assertFalse(toggle.disabled);
  });

  test('EnterpriseLockedInitially', async () => {
    await createSection({
      visible: true,
      disabledForEnterprise: true,
    });
    const toggle = $<SettingsToggleButtonElement>('webActuationToggle');
    assertTrue(!!toggle);
    assertTrue(isVisible(toggle));
    assertTrue(toggle.disabled);
    assertFalse(toggle.checked);
    assertTrue(!!toggle.pref);
    assertEquals(
        chrome.settingsPrivate.Enforcement.ENFORCED, toggle.pref.enforcement);
  });
});
