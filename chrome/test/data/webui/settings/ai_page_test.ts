// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// <if expr="_google_chrome">
import {OnDeviceAiBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
// </if>
import type {CrLinkRowElement, SettingsAiPageElement, SettingsSectionElement} from 'chrome://settings/settings.js';
import {AiPageInteractions, AiSettingsSection, loadTimeData, MetricsBrowserProxyImpl, OpenWindowProxyImpl, PrefsBrowserProxy, PrefService, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isChildVisible, isVisible} from 'chrome://webui-test/test_util.js';

import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
// <if expr="_google_chrome">
import {TestOnDeviceAiBrowserProxy} from './test_on_device_ai_browser_proxy.js';
// </if>
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: 'contextual_search.drive_consent_state',
      type: chrome.settingsPrivate.PrefType.NUMBER,
      value: 0,
    },
  ];
}

suite('AiPage', function() {
  let metricsBrowserProxy: TestMetricsBrowserProxy;
  let openWindowProxy: TestOpenWindowProxy;
  // <if expr="_google_chrome">
  let onDeviceAiBrowserProxy: TestOnDeviceAiBrowserProxy;
  // </if>
  let page: SettingsAiPageElement;
  let prefService: PrefService;

  suiteSetup(function() {
    metricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(metricsBrowserProxy);
    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);
    // <if expr="_google_chrome">
    onDeviceAiBrowserProxy = new TestOnDeviceAiBrowserProxy();
    OnDeviceAiBrowserProxyImpl.setInstance(onDeviceAiBrowserProxy);
    // </if>

    loadTimeData.overrideValues({
      showAiPage: true,
      showAiPageAiFeatureSection: true,
      showGoogleSearchAiModeWorkspaceControl: true,
    });
  });

  setup(async function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      aiSettingsSection: AiSettingsSection.NONE,
      showComposeControl: false,
      showPasswordChangeControl: false,
      showAiSuggestionsControl: false,
      showInlineCueMenuControl: false,
      showSkillsSettingPage: false,
      showDictationPage: false,
      showVoiceFeaturesPage: false,
      showAgentsSettings: false,
      showIndigoControl: false,
      showGoogleSearchAiModeWorkspaceControl: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();

    const prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();
  });

  teardown(function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      aiSettingsSection: AiSettingsSection.NONE,
      showComposeControl: false,
      showPasswordChangeControl: false,
      showAiSuggestionsControl: false,
      showInlineCueMenuControl: false,
      showSkillsSettingPage: false,
      showDictationPage: false,
      showVoiceFeaturesPage: false,
      showAgentsSettings: false,
      showIndigoControl: false,
      showGoogleSearchAiModeWorkspaceControl: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();
    Router.getInstance().resetRouteForTesting();
    metricsBrowserProxy.reset();
    openWindowProxy.reset();
    // <if expr="_google_chrome">
    onDeviceAiBrowserProxy.reset();
    // </if>
  });

  function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    page = document.createElement('settings-ai-page');
    Router.getInstance().navigateTo(routes.AI);
    document.body.appendChild(page);
  }

  async function verifyFeatureVisibilityMetrics(
      histogramName: string, visible: boolean) {
    const recordedHistograms =
        await metricsBrowserProxy.getArgs('recordBooleanHistogram');
    assertTrue(recordedHistograms.some(
        histogram =>
            histogramName === histogram[0] && visible === histogram[1]));
  }

  async function verifyFeatureInteractionMetrics(
      interaction: AiPageInteractions, action: string) {
    const result =
        await metricsBrowserProxy.whenCalled('recordAiPageInteractions');
    assertEquals(interaction, result);

    assertEquals(action, await metricsBrowserProxy.whenCalled('recordAction'));
  }

  test('FeatureRowsVisibility', async () => {
    // Case 1, a subset of the controls should be visible.
    loadTimeData.overrideValues({
      showComposeControl: true,
      showPasswordChangeControl: false,
      showAiSuggestionsControl: false,
      showSkillsSettingPage: true,
      showIndigoControl: false,
      showGoogleSearchAiModeWorkspaceControl: true,
      showAgentsSettings: true,
    });
    resetRouterForTesting();
    createPage();

    assertEquals(5, metricsBrowserProxy.getCallCount('recordBooleanHistogram'));

    assertTrue(isChildVisible(page, '#composeRowV2'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.Compose', true);

    assertFalse(isChildVisible(page, '#passwordChangeRowV2'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.PasswordChange', false);

    assertFalse(isChildVisible(page, '#aiSuggestionsRow'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.AiSuggestions', false);

    assertTrue(isChildVisible(page, '#skillsRow'));
    assertTrue(isChildVisible(page, '#agentsRow'));
    assertTrue(isChildVisible(page, '#googleSearchAiModeWorkspaceRow'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.GoogleSearchAiModeWorkspace', true);

    assertFalse(isChildVisible(page, '#indigoRow'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.Indigo', false);

    metricsBrowserProxy.resetResolver('recordBooleanHistogram');

    // No new metrics should get recorded on next AI page navigation.
    Router.getInstance().navigateTo(routes.AI);
    assertEquals(0, metricsBrowserProxy.getCallCount('recordBooleanHistogram'));

    // Case 2, a different subset of the controls should be visible.
    loadTimeData.overrideValues({
      showComposeControl: false,
      showPasswordChangeControl: true,
      showAiSuggestionsControl: true,
      showSkillsSettingPage: false,
      showIndigoControl: true,
      showGoogleSearchAiModeWorkspaceControl: false,
      showAgentsSettings: false,
    });
    resetRouterForTesting();
    createPage();
    assertEquals(5, metricsBrowserProxy.getCallCount('recordBooleanHistogram'));

    assertFalse(isChildVisible(page, '#composeRowV2'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.Compose', false);

    assertTrue(isChildVisible(page, '#passwordChangeRowV2'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.PasswordChange', true);

    assertTrue(isChildVisible(page, '#aiSuggestionsRow'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.AiSuggestions', true);

    assertFalse(isChildVisible(page, '#skillsRow'));
    assertFalse(isChildVisible(page, '#agentsRow'));
    assertFalse(isChildVisible(page, '#googleSearchAiModeWorkspaceRow'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.GoogleSearchAiModeWorkspace', false);

    assertTrue(isChildVisible(page, '#indigoRow'));
    await verifyFeatureVisibilityMetrics(
        'Settings.AiPage.ElementVisibility.Indigo', true);

    metricsBrowserProxy.resetResolver('recordBooleanHistogram');

    // No new metrics should get recorded on next AI page navigation.
    Router.getInstance().navigateTo(routes.AI);
    assertEquals(0, metricsBrowserProxy.getCallCount('recordBooleanHistogram'));
  });

  test('composeRow', async () => {
    loadTimeData.overrideValues({
      showAiPage: true,
      showComposeControl: true,
    });
    resetRouterForTesting();
    createPage();

    const composeRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#composeRowV2');

    assertTrue(!!composeRow);
    assertTrue(isVisible(composeRow));
    assertEquals('settings20:pen-spark', composeRow.startIcon);
    composeRow.click();
    await verifyFeatureInteractionMetrics(
        AiPageInteractions.COMPOSE_CLICK,
        'Settings.AiPage.ComposeEntryPointClick');

    const currentRoute = Router.getInstance().getCurrentRoute();
    assertEquals(routes.OFFER_WRITING_HELP, currentRoute);
    assertEquals(routes.AI, currentRoute.parent);
  });

  test('PasswordChangeRow', async () => {
    loadTimeData.overrideValues({
      showPasswordChangeControl: true,
    });
    createPage();

    const passwordChangeRow =
        page.shadowRoot.querySelector<HTMLElement>('#passwordChangeRowV2');
    assertTrue(!!passwordChangeRow);
    assertTrue(isVisible(passwordChangeRow));

    passwordChangeRow.click();
    await verifyFeatureInteractionMetrics(
        AiPageInteractions.PASSWORD_CHANGE_CLICK,
        'Settings.AiPage.PasswordChangeEntryPointClick');

    const url = await openWindowProxy.whenCalled('openUrl');
    assertEquals(url, loadTimeData.getString('passwordChangeSettingsUrl'));
  });

  test('NoPasswordChangeRowWhenFeatureDisabled', () => {
    loadTimeData.overrideValues({
      showPasswordChangeControl: false,
    });
    createPage();

    const passwordChangeRow =
        page.shadowRoot.querySelector<HTMLElement>('#passwordChangeRowV2');
    assertTrue(!!passwordChangeRow);
    assertFalse(isVisible(passwordChangeRow));
  });

  test('IndigoRow', async () => {
    loadTimeData.overrideValues({
      showIndigoControl: true,
      indigoSavedUrl: 'https://example.com/custom_saved',
    });
    createPage();

    const indigoRow = page.shadowRoot.querySelector<HTMLElement>('#indigoRow');
    assertTrue(!!indigoRow);
    assertTrue(isVisible(indigoRow));

    indigoRow.click();
    await verifyFeatureInteractionMetrics(
        AiPageInteractions.INDIGO_CLICK,
        'Settings.AiPage.IndigoEntryPointClick');

    const url = await openWindowProxy.whenCalled('openUrl');
    assertEquals(url, 'https://example.com/custom_saved');
  });

  test('NoIndigoRowWhenFeatureDisabled', () => {
    loadTimeData.overrideValues({
      showIndigoControl: false,
    });
    createPage();

    const indigoRow = page.shadowRoot.querySelector<HTMLElement>('#indigoRow');
    assertTrue(!!indigoRow);
    assertFalse(isVisible(indigoRow));
  });

  test('aiSuggestionsRow', async () => {
    loadTimeData.overrideValues({
      showAiPage: true,
      showAiSuggestionsControl: true,
    });
    resetRouterForTesting();
    createPage();

    const aiSuggestionsRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#aiSuggestionsRow');

    assertTrue(!!aiSuggestionsRow);
    assertTrue(isVisible(aiSuggestionsRow));
    assertEquals('settings20:button-auto', aiSuggestionsRow.startIcon);
    aiSuggestionsRow.click();
    await verifyFeatureInteractionMetrics(
        AiPageInteractions.AI_SUGGESTIONS_CLICK,
        'Settings.AiPage.AiSuggestionsEntryPointClick');

    const currentRoute = Router.getInstance().getCurrentRoute();
    assertEquals(routes.AI_SUGGESTIONS, currentRoute);
    assertEquals(routes.AI, currentRoute.parent);
  });

  test('inlineCueMenuRow', async () => {
    loadTimeData.overrideValues({
      showAiPage: true,
      showInlineCueMenuControl: true,
    });
    resetRouterForTesting();
    createPage();

    const inlineCueMenuRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#inlineCueMenuRow');

    assertTrue(!!inlineCueMenuRow);
    assertTrue(isVisible(inlineCueMenuRow));
    assertEquals('settings20:text-select-end', inlineCueMenuRow.startIcon);
    inlineCueMenuRow.click();
    await verifyFeatureInteractionMetrics(
        AiPageInteractions.INLINE_CUE_MENU_CLICK,
        'Settings.AiPage.InlineCueMenuEntryPointClick');

    const currentRoute = Router.getInstance().getCurrentRoute();
    assertEquals(routes.INLINE_CUE_MENU, currentRoute);
    assertEquals(routes.AI, currentRoute.parent);
  });

  test('skillsRow', () => {
    loadTimeData.overrideValues({
      showAiPage: true,
      showSkillsSettingPage: true,
    });
    resetRouterForTesting();
    createPage();

    const skillsRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#skillsRow');

    assertTrue(!!skillsRow);
    assertTrue(isVisible(skillsRow));
    assertEquals('settings20:flash-on-filled', skillsRow.startIcon);
    skillsRow.click();

    const currentRoute = Router.getInstance().getCurrentRoute();
    assertEquals(routes.SKILLS, currentRoute);
    assertEquals(routes.AI, currentRoute.parent);
  });

  test('dictationRow', () => {
    loadTimeData.overrideValues({
      showAiPage: true,
      showDictationPage: true,
      showVoiceFeaturesPage: false,
    });
    resetRouterForTesting();
    createPage();

    const dictationRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#dictationRow');

    assertTrue(!!dictationRow);
    assertTrue(isVisible(dictationRow));
    assertFalse(isChildVisible(page, '#voiceFeaturesRow'));
    assertEquals('privacy:mic', dictationRow.startIcon);
    dictationRow.click();

    const currentRoute = Router.getInstance().getCurrentRoute();
    assertEquals(routes.DICTATION, currentRoute);
    assertEquals(routes.AI, currentRoute.parent);
  });

  // <if expr="_google_chrome">
  test('onDeviceAiRow', async () => {
    loadTimeData.overrideValues({
      showAiPage: true,
      showOnDeviceAiAdvancedSettings: true,
    });
    resetRouterForTesting();
    createPage();

    const onDeviceAiRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#onDeviceAiRow');

    assertTrue(!!onDeviceAiRow);
    assertTrue(isVisible(onDeviceAiRow));
    assertEquals('settings20:screensaver-auto', onDeviceAiRow.startIcon);
    onDeviceAiRow.click();
    await verifyFeatureInteractionMetrics(
        AiPageInteractions.ON_DEVICE_AI_CLICK,
        'Settings.AiPage.OnDeviceAiEntryPointClick');

    const currentRoute = Router.getInstance().getCurrentRoute();
    assertEquals(routes.ON_DEVICE_AI, currentRoute);
    assertEquals(routes.AI, currentRoute.parent);
  });
  // </if>

  test('GoogleSearchAiModeRow', async () => {
    loadTimeData.overrideValues({
      showGoogleSearchAiModeWorkspaceControl: true,
    });
    createPage();

    const row = page.shadowRoot.querySelector<HTMLElement>(
        '#googleSearchAiModeWorkspaceRow');
    assertTrue(!!row);
    assertTrue(isVisible(row));

    await prefService.setPrefValue('contextual_search.drive_consent_state', 0);
    row.click();
    await verifyFeatureInteractionMetrics(
        AiPageInteractions.GOOGLE_SEARCH_AI_MODE_WORKSPACE_CLICK,
        'Settings.AiPage.GoogleSearchAiModeWorkspaceEntryPointClick');

    const url = await openWindowProxy.whenCalled('openUrl');
    assertEquals(loadTimeData.getString('googleSearchAiModeWorkspaceUrl'), url);
  });

  test('GoogleSearchAiModeRowRestricted', async () => {
    loadTimeData.overrideValues({
      showGoogleSearchAiModeWorkspaceControl: true,
    });
    createPage();

    const row = page.shadowRoot.querySelector<HTMLElement>(
        '#googleSearchAiModeWorkspaceRow');
    assertTrue(!!row);
    assertTrue(isVisible(row));

    await prefService.setPrefValue('contextual_search.drive_consent_state', 1);
    row.click();
    await verifyFeatureInteractionMetrics(
        AiPageInteractions.GOOGLE_SEARCH_AI_MODE_WORKSPACE_CLICK,
        'Settings.AiPage.GoogleSearchAiModeWorkspaceEntryPointClick');

    const url = await openWindowProxy.whenCalled('openUrl');
    assertEquals(
        loadTimeData.getString('googleSearchAiModeRestrictedUrl'), url);
  });

  test('NoGoogleSearchAiModeRowWhenFeatureDisabled', () => {
    loadTimeData.overrideValues({
      showGoogleSearchAiModeWorkspaceControl: false,
    });
    createPage();

    const row = page.shadowRoot.querySelector<HTMLElement>(
        '#googleSearchAiModeWorkspaceRow');
    assertTrue(!!row);
    assertFalse(isVisible(row));
  });

  test('agentsRow', () => {
    loadTimeData.overrideValues({
      showAiPage: true,
      showAgentsSettings: true,
    });
    resetRouterForTesting();
    createPage();

    const agentsRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#agentsRow');
    assertTrue(!!agentsRow);
    assertTrue(isVisible(agentsRow));
    assertEquals('settings20:button-magic', agentsRow.startIcon);
    agentsRow.click();

    const currentRoute = Router.getInstance().getCurrentRoute();
    assertEquals(routes.AI_AGENTS, currentRoute);
    assertEquals(routes.AI, currentRoute.parent);
  });

  test('SkillsRowAfterAiSuggestionsWhenRefreshDisabled', () => {
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      showAiPage: true,
      showSkillsSettingPage: true,
      showAiSuggestionsControl: true,
    });
    resetRouterForTesting();
    createPage();

    const featuresSection =
        page.shadowRoot.querySelector<SettingsSectionElement>(
            'settings-section');
    assertTrue(!!featuresSection);
    assertEquals(
        loadTimeData.getString('aiPageTitle'), featuresSection.pageTitle);

    const skillsRow = page.shadowRoot.querySelector<HTMLElement>('#skillsRow');
    const aiSuggestionsRow =
        page.shadowRoot.querySelector<HTMLElement>('#aiSuggestionsRow');
    assertTrue(!!skillsRow);
    assertTrue(!!aiSuggestionsRow);
    assertTrue(isVisible(skillsRow));
    assertTrue(isVisible(aiSuggestionsRow));
    assertTrue(
        !!(aiSuggestionsRow.compareDocumentPosition(skillsRow) &
           Node.DOCUMENT_POSITION_FOLLOWING));
  });

  test('SettingsRefresh2026RowsMovedAndReordered', () => {
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI,
      showGoogleSearchAiModeWorkspaceControl: true,
      showInlineCueMenuControl: true,
      showSkillsSettingPage: true,
      showAiSuggestionsControl: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetRouterForTesting();
    createPage();

    const featuresSection =
        page.shadowRoot.querySelector<SettingsSectionElement>(
            'settings-section');
    assertTrue(!!featuresSection);
    assertEquals(
        loadTimeData.getString('aiFeaturesSectionTitle'),
        featuresSection.pageTitle);

    assertFalse(
        !!page.shadowRoot.querySelector('#googleSearchAiModeWorkspaceRow'));
    assertFalse(!!page.shadowRoot.querySelector('#inlineCueMenuRow'));
    assertFalse(page.getFocusConfig().has(routes.INLINE_CUE_MENU.path));

    const skillsRow = page.shadowRoot.querySelector<HTMLElement>('#skillsRow');
    const aiSuggestionsRow =
        page.shadowRoot.querySelector<HTMLElement>('#aiSuggestionsRow');
    assertTrue(!!skillsRow);
    assertTrue(!!aiSuggestionsRow);
    assertTrue(isVisible(skillsRow));
    assertTrue(isVisible(aiSuggestionsRow));
    assertTrue(
        !!(skillsRow.compareDocumentPosition(aiSuggestionsRow) &
           Node.DOCUMENT_POSITION_FOLLOWING));
  });

  test('SettingsRefresh2026InlineCueMenuFallbackWhenNoGemini', () => {
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.NONE,
      showInlineCueMenuControl: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetRouterForTesting();
    createPage();

    const inlineCueMenuRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#inlineCueMenuRow');
    assertTrue(!!inlineCueMenuRow);
    assertTrue(isVisible(inlineCueMenuRow));
    assertEquals('settings20:text-analysis', inlineCueMenuRow.startIcon);

    const startIcon = inlineCueMenuRow.shadowRoot.querySelector('cr-icon');
    assertTrue(!!startIcon);
    assertTrue(!!startIcon.shadowRoot.querySelector('svg'));

    assertEquals(
        inlineCueMenuRow, page.getAssociatedControlFor('inlineCueMenu'));
    assertEquals(
        '#inlineCueMenuRow',
        page.getFocusConfig().get(routes.INLINE_CUE_MENU.path));
  });

  test(
      'SettingsRefresh2026FeaturesSectionHiddenWhenOnlyWorkspaceControl',
      () => {
        loadTimeData.overrideValues({
          settingsRefresh2026: 'settings-refresh-2026',
          showAiPage: true,
          aiSettingsSection: AiSettingsSection.GEMINI,
          showPasswordChangeControl: false,
          showComposeControl: false,
          showAiSuggestionsControl: false,
          showInlineCueMenuControl: false,
          showSkillsSettingPage: false,
          showDictationPage: false,
          showVoiceFeaturesPage: false,
          showIndigoControl: false,
          showGoogleSearchAiModeWorkspaceControl: true,
        });
        document.documentElement.toggleAttribute('settings-refresh-2026', true);
        resetRouterForTesting();
        createPage();

        const featuresSection =
            page.shadowRoot.querySelector<SettingsSectionElement>(
                'settings-section');
        assertTrue(!!featuresSection);
        assertEquals(
            loadTimeData.getString('aiFeaturesSectionTitle'),
            featuresSection.pageTitle);
        assertFalse(isVisible(featuresSection));
      });

  test(
      'SettingsRefresh2026FeaturesSectionHiddenWhenOnlyInlineCueMenuInGemini',
      () => {
        loadTimeData.overrideValues({
          settingsRefresh2026: 'settings-refresh-2026',
          showAiPage: true,
          aiSettingsSection: AiSettingsSection.GEMINI,
          showPasswordChangeControl: false,
          showComposeControl: false,
          showAiSuggestionsControl: false,
          showInlineCueMenuControl: true,
          showSkillsSettingPage: false,
          showDictationPage: false,
          showVoiceFeaturesPage: false,
          showIndigoControl: false,
          showGoogleSearchAiModeWorkspaceControl: false,
        });
        document.documentElement.toggleAttribute('settings-refresh-2026', true);
        resetRouterForTesting();
        createPage();

        const featuresSection =
            page.shadowRoot.querySelector<SettingsSectionElement>(
                'settings-section');
        assertTrue(!!featuresSection);
        assertEquals(
            loadTimeData.getString('aiFeaturesSectionTitle'),
            featuresSection.pageTitle);
        assertFalse(isVisible(featuresSection));
      });

  test('voiceFeaturesRow', () => {
    loadTimeData.overrideValues({
      showAiPage: true,
      showDictationPage: false,
      showVoiceFeaturesPage: true,
    });
    resetRouterForTesting();
    createPage();

    const voiceFeaturesRow =
        page.shadowRoot.querySelector<CrLinkRowElement>('#voiceFeaturesRow');

    assertTrue(!!voiceFeaturesRow);
    assertTrue(isVisible(voiceFeaturesRow));
    assertFalse(isChildVisible(page, '#dictationRow'));
    // <if expr="_google_chrome">
    assertEquals('settings-internal:audio-spark', voiceFeaturesRow.startIcon);
    // </if>
    // <if expr="not _google_chrome">
    assertEquals('privacy:mic', voiceFeaturesRow.startIcon);
    // </if>
    voiceFeaturesRow.click();

    const currentRoute = Router.getInstance().getCurrentRoute();
    assertEquals(routes.VOICE_FEATURES, currentRoute);
    assertEquals(routes.AI, currentRoute.parent);
  });
});
