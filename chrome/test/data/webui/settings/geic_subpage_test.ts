// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/settings.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {CrCollapseElement, CrExpandButtonElement} from 'chrome://settings/lazy_load.js';
import {AiSettingsSection, GlicAssistantSelection, GlicBrowserProxyImpl, loadTimeData, MetricsBrowserProxyImpl, OpenWindowProxyImpl, PrefsBrowserProxy, PrefService, resetRouterForTesting, SettingsGlicPageFeaturePrefName as PrefName} from 'chrome://settings/settings.js';
import type {SettingsGeicAssistantSwitcherElement, SettingsGeicSubpageElement, SettingsGlicWebActuationSectionElement, SettingsToggleButtonElement} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestGlicBrowserProxy} from './test_glic_browser_proxy.js';
import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

interface CreatePageOptions {
  showDevicePolicyToggle: boolean;
  webActuationVisible: boolean;
  webActuationEnabled: boolean;
  isWebActuationDisabledForEnterprise: boolean;
}

suite('GeicSubpage', function() {
  let page: SettingsGeicSubpageElement;
  let prefService: PrefService;
  let prefsBrowserProxy: TestPrefsBrowserProxy;
  let glicBrowserProxy: TestGlicBrowserProxy;
  let openWindowProxy: TestOpenWindowProxy;
  let metricsBrowserProxy: TestMetricsBrowserProxy;

  suiteSetup(function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI_ENTERPRISE,
    });
    resetRouterForTesting();
  });

  function getSection(): SettingsGlicWebActuationSectionElement {
    const section =
        page.shadowRoot.querySelector('settings-glic-web-actuation-section');
    assertTrue(!!section);
    return section;
  }

  function assertUserAction(userAction: string) {
    const userActions = metricsBrowserProxy.getArgs('recordAction');
    assertEquals(1, userActions.length);
    assertTrue(userActions.includes(userAction));
    metricsBrowserProxy.reset();
  }

  async function createPage({
    showDevicePolicyToggle = false,
    webActuationVisible = false,
    webActuationEnabled = false,
    isWebActuationDisabledForEnterprise,
  }: Partial<CreatePageOptions> = {}): Promise<void> {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      ...(isWebActuationDisabledForEnterprise === undefined ?
              {} :
              {isWebActuationDisabledForEnterprise}),
    });
    metricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(metricsBrowserProxy);

    glicBrowserProxy = new TestGlicBrowserProxy();
    glicBrowserProxy.setWebActuationToggleVisibilityResponse(
        webActuationVisible);
    glicBrowserProxy.setWebActuationEnabledResponse(webActuationEnabled);
    glicBrowserProxy.setShowGeicDevicePolicyToggle(showDevicePolicyToggle);
    GlicBrowserProxyImpl.setInstance(glicBrowserProxy);

    page = document.createElement('settings-geic-subpage');
    document.body.appendChild(page);
    await Promise.all([
      glicBrowserProxy.whenCalled('getWebActuationToggleVisibility'),
      glicBrowserProxy.whenCalled('getWebActuationEnabled'),
      glicBrowserProxy.whenCalled('getShowGeicDevicePolicyToggle'),
    ]);
    await microtasksFinished();
    const webActuationSection = getSection();
    for (const collapse of page.shadowRoot.querySelectorAll('cr-collapse')) {
      collapse.noAnimation = true;
    }
    for (const collapse of webActuationSection.shadowRoot.querySelectorAll(
             'cr-collapse')) {
      collapse.noAnimation = true;
    }
  }

  setup(async function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isWebActuationDisabledForEnterprise: false,
      webActuationToggleSublabel:
          'Custom sublabel <a href="#" target="_blank">Learn more</a>',
      webActuationLearnMoreUrl:
          'https://docs.cloud.google.com/gemini/enterprise/docs/get-started?hl=en-US',
      webActuationEnabledAction: 'Geic.Settings.WebActuation.Enabled',
      webActuationDisabledAction: 'Geic.Settings.WebActuation.Disabled',
      webActuationLearnMoreAction:
          'Settings.AiPage.Geic.WebActuationToggleLearnMoreClicked',
    });
    prefsBrowserProxy = new TestPrefsBrowserProxy([
      {
        key: PrefName.TABSTRIP_BUTTON_ENABLED,
        type: chrome.settingsPrivate.PrefType.BOOLEAN,
        value: true,
      },
      {
        key: PrefName.DEFAULT_TAB_CONTEXT_ENABLED,
        type: chrome.settingsPrivate.PrefType.BOOLEAN,
        value: true,
      },
    ]);
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);
    await createPage();
  });

  suite('Default', () => {
    test('DefaultTabAccessToggleLearnMoreLink', async () => {
      const expandRow = page.shadowRoot.querySelector<HTMLElement>(
          '#defaultTabAccessExpandRow');
      const infoCollapse = page.shadowRoot.querySelector<CrCollapseElement>(
          '#defaultTabAccessInfoCollapse');
      assertTrue(!!expandRow);
      assertTrue(!!infoCollapse);
      assertFalse(infoCollapse.opened);

      const link = expandRow.querySelector('a');
      assertTrue(!!link);
      link.click();
      await microtasksFinished();
      assertFalse(infoCollapse.opened);

      const url = await openWindowProxy.whenCalled('openUrl');
      assertTrue(
          url.startsWith(
              'https://docs.cloud.google.com/gemini/enterprise/docs/get-started'),
          url);
      assertEquals(page.i18n('geicDefaultTabAccessToggleLearnMoreUrl'), url);
    });

    test('TabstripButtonTogglePref', async () => {
      const toggle = page.shadowRoot.querySelector<SettingsToggleButtonElement>(
          '#tabstripButtonToggle');
      assertTrue(!!toggle);

      assertTrue(
          await prefService.setPrefValue(PrefName.TABSTRIP_BUTTON_ENABLED, true));
      await microtasksFinished();
      assertTrue(toggle.checked);

      toggle.$.control.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.TABSTRIP_BUTTON_ENABLED).value);
      assertFalse(toggle.checked);
    });

    test('DefaultTabAccessTogglePref', async () => {
      const toggle = page.shadowRoot.querySelector<SettingsToggleButtonElement>(
          '#defaultTabAccessToggle');
      assertTrue(!!toggle);

      assertTrue(await prefService.setPrefValue(
          PrefName.DEFAULT_TAB_CONTEXT_ENABLED, false));
      await microtasksFinished();
      assertFalse(toggle.checked);

      toggle.$.control.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);
      assertTrue(toggle.checked);
    });

    test('DefaultTabAccessExpand', async () => {
      const expandRow = page.shadowRoot.querySelector<HTMLElement>(
          '#defaultTabAccessExpandRow');
      const toggle = page.shadowRoot.querySelector<SettingsToggleButtonElement>(
          '#defaultTabAccessToggle');
      const expandButton = page.shadowRoot.querySelector<CrExpandButtonElement>(
          '#defaultTabAccessExpandButton');
      const infoCollapse = page.shadowRoot.querySelector<CrCollapseElement>(
          '#defaultTabAccessInfoCollapse');
      assertTrue(!!expandRow);
      assertTrue(!!toggle);
      assertTrue(!!expandButton);
      assertTrue(!!infoCollapse);
      assertTrue(await prefService.setPrefValue(
          PrefName.DEFAULT_TAB_CONTEXT_ENABLED, false));
      await microtasksFinished();
      assertFalse(infoCollapse.opened);

      // Clicking the expand row expands and collapses the info without
      // changing the pref.
      expandRow.click();
      await microtasksFinished();
      assertTrue(infoCollapse.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);

      expandRow.click();
      await microtasksFinished();
      assertFalse(infoCollapse.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);

      // Clicking the sublabel text outside the link also expands and collapses
      // without changing the pref or opening the learn-more URL.
      const subLabel =
          expandRow.querySelector<HTMLElement>('.cr-secondary-text');
      assertTrue(!!subLabel);
      subLabel.click();
      await microtasksFinished();
      assertTrue(infoCollapse.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);
      assertEquals(0, openWindowProxy.getCallCount('openUrl'));

      subLabel.click();
      await microtasksFinished();
      assertFalse(infoCollapse.opened);
      assertEquals(0, openWindowProxy.getCallCount('openUrl'));

      // Clicking anywhere on the toggle button host (right of the divider)
      // toggles the pref.
      toggle.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);
      toggle.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);

      // Clicking the expand button also expands and collapses the info without
      // changing the pref.
      expandButton.click();
      await microtasksFinished();
      assertTrue(infoCollapse.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);

      expandButton.click();
      await microtasksFinished();
      assertFalse(infoCollapse.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);
    });

    test('IntroSectionAlwaysVisible', () => {
      const introSection =
          page.shadowRoot.querySelector<HTMLElement>('#introSection');
      assertTrue(!!introSection);
      assertTrue(isVisible(introSection));
      const introHeading =
          page.shadowRoot.querySelector<HTMLElement>('#introHeading');
      const introDescription =
          page.shadowRoot.querySelector<HTMLElement>('#introDescription');
      assertTrue(!!introHeading);
      assertTrue(!!introDescription);
      assertEquals(
          page.i18n('geicIntroHeading'), introHeading.textContent.trim());
      assertEquals(
          page.i18n('geicIntroDescription'),
          introDescription.textContent.trim());
    });

    test('DevicePolicyRowHiddenByDefault', () => {
      assertFalse(!!page.shadowRoot.querySelector('#assistantSwitcher'));
    });

    test('DevicePolicySwitcherConfigured', async () => {
      await createPage({showDevicePolicyToggle: true});

      const switcher =
          page.shadowRoot.querySelector<SettingsGeicAssistantSwitcherElement>(
              '#assistantSwitcher');
      assertTrue(!!switcher);
      assertTrue(isVisible(switcher));
      assertEquals(GlicAssistantSelection.CONSUMER, switcher.targetSelection);
    });

    test('DevicePolicySwitcherUpdatesWhenVisibilityChanges', async () => {
      await createPage({showDevicePolicyToggle: false});
      assertFalse(!!page.shadowRoot.querySelector('#assistantSwitcher'));

      webUIListenerCallback('show-geic-device-policy-toggle-changed', true);
      await microtasksFinished();
      assertTrue(isVisible(
          page.shadowRoot.querySelector<SettingsGeicAssistantSwitcherElement>(
              '#assistantSwitcher')));

      webUIListenerCallback('show-geic-device-policy-toggle-changed', false);
      await microtasksFinished();
      assertFalse(!!page.shadowRoot.querySelector('#assistantSwitcher'));
    });

    test('WebActuationSectionHiddenByDefault', async () => {
      const section = getSection();
      assertTrue(section.hidden);
      assertTrue(section.hasAttribute('hidden'));
      assertFalse(isVisible(section));

      const toggle =
          section.shadowRoot.querySelector<SettingsToggleButtonElement>(
              '#webActuationToggle');
      assertTrue(!!toggle);
      assertFalse(isVisible(toggle));

      webUIListenerCallback(
          'glic-web-actuation-toggle-visibility-changed', true);
      await microtasksFinished();
      assertFalse(section.hidden);
      assertFalse(section.hasAttribute('hidden'));
      assertTrue(isVisible(section));
      assertTrue(isVisible(toggle));

      webUIListenerCallback(
          'glic-web-actuation-toggle-visibility-changed', false);
      await microtasksFinished();
      assertTrue(section.hidden);
      assertTrue(section.hasAttribute('hidden'));
      assertFalse(isVisible(section));
      assertFalse(isVisible(toggle));
    });

    test('WebActuationSectionVisibleAndToggles', async () => {
      await createPage({webActuationVisible: true});
      const section = getSection();
      assertTrue(isVisible(section));

      const toggle =
          section.shadowRoot.querySelector<SettingsToggleButtonElement>(
              '#webActuationToggle');
      assertTrue(!!toggle);
      assertTrue(isVisible(toggle));
      assertFalse(toggle.disabled);
      assertFalse(toggle.checked);

      const infoCard = section.shadowRoot.querySelector<CrCollapseElement>(
          '#webActuationInfoCollapse');
      assertTrue(!!infoCard);
      assertFalse(infoCard.opened);

      const expandRow = section.shadowRoot.querySelector<HTMLElement>(
          '#webActuationExpandRow');
      assertTrue(!!expandRow);
      const link = expandRow.querySelector('a');
      assertTrue(!!link);
      link.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      assertEquals(
          'Settings.AiPage.Geic.WebActuationToggleLearnMoreClicked',
          await metricsBrowserProxy.whenCalled('recordAction'));
      assertEquals(
          'https://docs.cloud.google.com/gemini/enterprise/docs/' +
              'get-started?hl=en-US',
          await openWindowProxy.whenCalled('openUrl'));
      metricsBrowserProxy.reset();

      toggle.$.control.click();
      await microtasksFinished();
      assertTrue(toggle.checked);
      assertTrue(infoCard.opened);
      let enabled = await glicBrowserProxy.whenCalled('setWebActuationEnabled');
      assertTrue(enabled);
      assertUserAction('Geic.Settings.WebActuation.Enabled');

      glicBrowserProxy.resetResolver('setWebActuationEnabled');
      toggle.$.control.click();
      await microtasksFinished();
      assertFalse(toggle.checked);
      assertFalse(infoCard.opened);
      enabled = await glicBrowserProxy.whenCalled('setWebActuationEnabled');
      assertFalse(enabled);
      assertUserAction('Geic.Settings.WebActuation.Disabled');
    });

    test('WebActuationSectionVisibleLockedByEnterprise', async () => {
      await createPage({
        webActuationVisible: true,
        webActuationEnabled: true,
        isWebActuationDisabledForEnterprise: true,
      });
      const section = getSection();
      assertTrue(isVisible(section));

      const toggle =
          section.shadowRoot.querySelector<SettingsToggleButtonElement>(
              '#webActuationToggle');
      assertTrue(!!toggle);
      assertTrue(isVisible(toggle));
      assertTrue(toggle.disabled);
      assertFalse(toggle.checked);
      assertTrue(!!toggle.pref);
      assertEquals(
          chrome.settingsPrivate.Enforcement.ENFORCED, toggle.pref.enforcement);

      const infoCard = section.shadowRoot.querySelector<CrCollapseElement>(
          '#webActuationInfoCollapse');
      assertTrue(!!infoCard);
      assertFalse(infoCard.opened);

      webUIListenerCallback('glic-web-actuation-enabled-changed', false);
      await microtasksFinished();
      assertFalse(infoCard.opened);
      webUIListenerCallback('glic-web-actuation-enabled-changed', true);
      await microtasksFinished();
      assertFalse(infoCard.opened);
      assertFalse(toggle.checked);
    });
  });

  suite('LearnMoreEnabled', () => {
    test('DefaultTabAccessToggleLearnMoreOverride', async () => {
      const expandRow = page.shadowRoot.querySelector<HTMLElement>(
          '#defaultTabAccessExpandRow');
      assertTrue(!!expandRow);

      const link = expandRow.querySelector('a');
      assertTrue(!!link);
      link.click();

      const url = await openWindowProxy.whenCalled('openUrl');
      assertEquals('https://google.com/?hl=en-US', url);
    });
  });
});
