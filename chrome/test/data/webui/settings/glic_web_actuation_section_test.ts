// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/settings.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {CrCollapseElement, CrExpandButtonElement} from 'chrome://settings/lazy_load.js';
import {GlicBrowserProxyImpl, loadTimeData, MetricsBrowserProxyImpl, OpenWindowProxyImpl, PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import type {SettingsGlicWebActuationSectionElement, SettingsToggleButtonElement} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestGlicBrowserProxy} from './test_glic_browser_proxy.js';
import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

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

  function assertUserAction(userAction: string) {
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

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isWebActuationDisabledForEnterprise: false,
      webActuationToggleSublabel:
          'Gemini in Chrome <a href="#" target="_blank">Learn more</a>',
      webActuationLearnMoreUrl: 'https://support.google.com/gemini?p=gic_agent',
      webActuationToggleConsider2: 'Use Gemini carefully',
      webActuationEnabledAction: 'Glic.Settings.WebActuation.Enabled',
      webActuationDisabledAction: 'Glic.Settings.WebActuation.Disabled',
      webActuationLearnMoreAction:
          'Settings.AiPage.GlicShortcuts.WebActuationToggleLearnMoreClicked',
    });
    const prefsBrowserProxy = new TestPrefsBrowserProxy([]);
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    await PrefService.getInstance().whenInitialized();
  });

  test('HiddenWhenNotVisible', async () => {
    await createSection({visible: false});
    assertTrue(element.hidden);
    assertFalse(isVisible(element));
    assertFalse(isVisible($('webActuationToggle')));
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

  test('LoadTimeDataDrivesStringsUrlAndMetrics', async () => {
    loadTimeData.overrideValues({
      webActuationToggleSublabel:
          'Custom sublabel <a href="#" target="_blank" ' +
          'aria-label="Custom aria" aria-description="Opens new tab">' +
          'Learn more</a>',
      webActuationLearnMoreUrl: 'https://example.com/custom-actuation',
      webActuationToggleConsider2: 'Custom plain consider 2',
      webActuationEnabledAction: 'Custom.WebActuation.Enabled',
      webActuationDisabledAction: 'Custom.WebActuation.Disabled',
      webActuationLearnMoreAction: 'Custom.WebActuation.LearnMore',
    });

    await createSection({visible: true});
    assertFalse(element.hidden);

    const expandRow = $('webActuationExpandRow');
    assertTrue(!!expandRow);
    const expandButton = $<CrExpandButtonElement>('webActuationExpandButton');
    assertTrue(!!expandButton);
    const toggle = $<SettingsToggleButtonElement>('webActuationToggle');
    assertTrue(!!toggle);
    assertTrue(isVisible(toggle));
    assertFalse(toggle.disabled);
    assertFalse(toggle.checked);
    assertTrue(expandRow.textContent.includes('Custom sublabel'));

    const link = expandRow.querySelector('a');
    assertTrue(!!link);
    assertEquals('Custom aria', link.getAttribute('aria-label'));
    assertEquals('Opens new tab', link.getAttribute('aria-description'));
    link.click();
    await microtasksFinished();
    assertEquals(
        'Custom.WebActuation.LearnMore',
        await metricsBrowserProxy.whenCalled('recordAction'));
    assertEquals(
        'https://example.com/custom-actuation',
        await openWindowProxy.whenCalled('openUrl'));
    metricsBrowserProxy.reset();

    const infoCard = $<CrCollapseElement>('webActuationInfoCollapse');
    assertTrue(!!infoCard);
    assertFalse(infoCard.opened);
    assertTrue(infoCard.textContent.includes(
        element.i18n('webActuationToggleWhenOn1')));
    assertTrue(infoCard.textContent.includes(
        element.i18n('webActuationToggleWhenOn2')));
    assertTrue(infoCard.textContent.includes('Custom plain consider 2'));

    // Expand row and expand button toggle details without flipping pref.
    expandRow.click();
    await microtasksFinished();
    assertTrue(infoCard.opened);
    assertFalse(toggle.checked);
    assertEquals(0, glicBrowserProxy.getCallCount('setWebActuationEnabled'));

    expandButton.click();
    await microtasksFinished();
    assertFalse(infoCard.opened);

    // Clicking anywhere on the toggle button host (right of the divider)
    // updates proxy, collapse state, and configured user actions.
    toggle.click();
    await microtasksFinished();
    assertTrue(toggle.checked);
    assertTrue(infoCard.opened);
    let enabled = await glicBrowserProxy.whenCalled('setWebActuationEnabled');
    assertTrue(enabled);
    assertUserAction('Custom.WebActuation.Enabled');
    glicBrowserProxy.resetResolver('setWebActuationEnabled');

    toggle.click();
    await microtasksFinished();
    assertFalse(toggle.checked);
    assertFalse(infoCard.opened);
    enabled = await glicBrowserProxy.whenCalled('setWebActuationEnabled');
    assertFalse(enabled);
    assertUserAction('Custom.WebActuation.Disabled');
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
    assertTrue(!!toggle);
    assertTrue(toggle.checked);

    const infoCard = $<CrCollapseElement>('webActuationInfoCollapse');
    assertTrue(!!infoCard);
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

  test('CardLayoutTogglesCardClassAndAttribute', async () => {
    await createSection();
    assertFalse(element.cardLayout);
    assertFalse(element.hasAttribute('card-layout'));
    assertFalse(!!element.shadowRoot.querySelector('.card'));

    element.cardLayout = true;
    await microtasksFinished();
    assertTrue(element.hasAttribute('card-layout'));
    assertTrue(!!element.shadowRoot.querySelector('.card'));

    element.cardLayout = false;
    await microtasksFinished();
    assertFalse(element.hasAttribute('card-layout'));
    assertFalse(!!element.shadowRoot.querySelector('.card'));
  });
});
