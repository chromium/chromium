// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import {agentsBrowserProxyFactory} from 'chrome://settings/lazy_load.js';
// <if expr="_google_chrome">
import {OnDeviceAiBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
// </if>
import type {SettingsAiPageIndexElement, SettingsGlicPageElement} from 'chrome://settings/settings.js';
import {AiSettingsSection, loadTimeData, PrefService, resetRouterForTesting, Router, routes} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertGT, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestAgentsBrowserProxy} from './test_agents_browser_proxy.js';
// <if expr="_google_chrome">
import {TestOnDeviceAiBrowserProxy} from './test_on_device_ai_browser_proxy.js';
// </if>

suite('AiPageIndex', function() {
  let index: SettingsAiPageIndexElement;

  async function createAiPageIndex(): Promise<void> {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    await PrefService.getInstance().whenInitialized();
    index = document.createElement('settings-ai-page-index');
    document.body.appendChild(index);
    // Wait for deferred route switching in currentRouteChanged(), which is
    // scheduled in a microtask.
    return microtasksFinished();
  }

  function assertActiveViews(ids: string[]) {
    for (const id of ids) {
      assertTrue(
          !!index.$.viewManager.querySelector(`#${id}.active[slot=view]`));
    }
  }

  setup(function() {
    const {instance} =
        agentsBrowserProxyFactory.createForTest(new TestAgentsBrowserProxy());
    agentsBrowserProxyFactory.setInstance(instance);
    // <if expr="_google_chrome">
    OnDeviceAiBrowserProxyImpl.setInstance(new TestOnDeviceAiBrowserProxy());
    // </if>
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      showAiPage: true,
      showAiPageAiFeatureSection: true,
      showComposeControl: true,
      aiSettingsSection: AiSettingsSection.GEMINI,
      enableAiModeSearchSetting: true,
      showGoogleSearchAiModeWorkspaceControl: false,
      actorLoginFederatedLoginSupportEnabled: true,
      showAiSuggestionsControl: true,
      showInlineCueMenuControl: true,
      showDictationPage: true,
      showVoiceFeaturesPage: false,
      showAgentsSettings: true,
      // <if expr="_google_chrome">
      showOnDeviceAiAdvancedSettings: true,
      // </if>
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();
    return createAiPageIndex();
  });

  teardown(function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      aiSettingsSection: AiSettingsSection.GEMINI,
      enableAiModeSearchSetting: true,
      showGoogleSearchAiModeWorkspaceControl: false,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();
  });

  test('Routing', async function() {
    const defaultViews = [
      'aiInfoCard',
      'aiModeSearch',
      'glic',
      'parent',
    ];

    assertEquals(routes.BASIC, Router.getInstance().getCurrentRoute());
    assertActiveViews(defaultViews);

    Router.getInstance().navigateTo(routes.AI);
    await microtasksFinished();
    assertActiveViews(defaultViews);

    Router.getInstance().navigateTo(routes.OFFER_WRITING_HELP);
    await microtasksFinished();
    assertActiveViews(['compose']);

    Router.getInstance().navigateTo(routes.GEMINI);
    await microtasksFinished();
    assertActiveViews(['gemini']);

    Router.getInstance().navigateTo(routes.GEMINI_LOGIN);
    await microtasksFinished();
    assertActiveViews(['geminiLoginPermissions']);

    Router.getInstance().navigateTo(routes.AI_SUGGESTIONS);
    await microtasksFinished();
    assertActiveViews(['aiSuggestions']);

    Router.getInstance().navigateTo(routes.INLINE_CUE_MENU);
    await microtasksFinished();
    assertActiveViews(['inlineCueMenu']);

    Router.getInstance().navigateTo(routes.DICTATION);
    await microtasksFinished();
    assertActiveViews(['dictation']);

    Router.getInstance().navigateTo(routes.AI_AGENTS);
    await microtasksFinished();
    assertActiveViews(['agents']);

    // <if expr="_google_chrome">
    Router.getInstance().navigateTo(routes.ON_DEVICE_AI);
    await microtasksFinished();
    assertActiveViews(['onDeviceAi']);
    // </if>
  });

  test('aiFeaturesSectionVisibility', async function() {
    assertTrue(!!index.$.viewManager.querySelector('#parent[slot=view]'));

    loadTimeData.overrideValues({
      showAiPage: true,
      showAiPageAiFeatureSection: false,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(!!index.$.viewManager.querySelector('#parent[slot=view]'));
  });

  test('aiModeSearchSectionVisibility', async function() {
    assertTrue(!!index.$.viewManager.querySelector('#aiModeSearch[slot=view]'));

    loadTimeData.overrideValues({
      showAiPage: true,
      enableAiModeSearchSetting: false,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(
        !!index.$.viewManager.querySelector('#aiModeSearch[slot=view]'));
  });

  test('aiSettingsSectionVisibilityNone', async function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.NONE,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(!!index.$.viewManager.querySelector('#glic[slot=view]'));
    assertFalse(!!index.$.viewManager.querySelector('#geic[slot=view]'));
  });

  test('aiSettingsSectionVisibilityGemini', async function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertTrue(!!index.$.viewManager.querySelector('#glic[slot=view]'));
    assertFalse(!!index.$.viewManager.querySelector('#geic[slot=view]'));
  });

  test('aiSettingsSectionVisibilityGeminiEnterprise', async function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI_ENTERPRISE,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(!!index.$.viewManager.querySelector('#glic[slot=view]'));
    assertTrue(!!index.$.viewManager.querySelector('#geic[slot=view]'));
  });

  test('GeminiEnterpriseRoutingAndDataParentViewId', async function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI_ENTERPRISE,
    });
    resetRouterForTesting();
    await createAiPageIndex();

    Router.getInstance().navigateTo(routes.GEMINI_ENTERPRISE);
    await microtasksFinished();
    assertActiveViews(['geminiEnterprise']);

    assertTrue(!!index.$.viewManager.querySelector(
        '#geminiEnterprise[slot=view][data-parent-view-id=geic]'));
  });

  test('dictationSectionVisibility', async function() {
    assertTrue(!!index.$.viewManager.querySelector('#dictation[slot=view]'));
    assertFalse(
        !!index.$.viewManager.querySelector('#voiceFeatures[slot=view]'));

    loadTimeData.overrideValues({
      showAiPage: true,
      showDictationPage: false,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(!!index.$.viewManager.querySelector('#dictation[slot=view]'));
  });

  test('voiceFeaturesRoutingAndVisibility', async function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      showDictationPage: false,
      showVoiceFeaturesPage: true,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(!!index.$.viewManager.querySelector('#dictation[slot=view]'));
    assertTrue(!!index.$.viewManager.querySelector(
        '#voiceFeatures[slot=view][data-parent-view-id=parent]'));

    Router.getInstance().navigateTo(routes.VOICE_FEATURES);
    await microtasksFinished();
    assertActiveViews(['voiceFeatures']);

    loadTimeData.overrideValues({
      showAiPage: true,
      showVoiceFeaturesPage: false,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(
        !!index.$.viewManager.querySelector('#voiceFeatures[slot=view]'));
  });

  test('agentsSectionVisibility', async function() {
    assertTrue(!!index.$.viewManager.querySelector('#agents[slot=view]'));

    loadTimeData.overrideValues({
      showAiPage: true,
      showAgentsSettings: false,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(!!index.$.viewManager.querySelector('#agents[slot=view]'));
  });

  // <if expr="_google_chrome">
  test('onDeviceAiSectionVisibility', async function() {
    assertTrue(!!index.$.viewManager.querySelector('#onDeviceAi[slot=view]'));

    loadTimeData.overrideValues({
      showAiPage: true,
      showOnDeviceAiAdvancedSettings: false,
    });
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(!!index.$.viewManager.querySelector('#onDeviceAi[slot=view]'));
  });
  // </if>

  // Test that the child views are properly annotated.
  test('DataParentViewId', function() {
    const childViewsId = [
      'agents',
      'compose',
      'aiSuggestions',
      'inlineCueMenu',
      'dictation',
      // <if expr="_google_chrome">
      'onDeviceAi',
      // </if>
    ];
    for (const id of childViewsId) {
      assertTrue(!!index.$.viewManager.querySelector(
          `#${id}[slot=view][data-parent-view-id=parent]`));
    }

    assertTrue(!!index.$.viewManager.querySelector(
        '#gemini[slot=view][data-parent-view-id=glic]'));
    assertTrue(!!index.$.viewManager.querySelector(
        '#geminiLoginPermissions[slot=view][data-parent-view-id=gemini]'));
  });

  // Minimal (non-exhaustive) tests to ensure SearchableViewContainerMixinLit is
  // inherited correctly.
  test('Search', async function() {
    function assertVisibleViews(visible: string[], hidden: string[]) {
      for (const id of visible) {
        assertTrue(isVisible(index.$.viewManager.querySelector(`#${id}`)), id);
      }

      for (const id of hidden) {
        assertFalse(isVisible(index.$.viewManager.querySelector(`#${id}`)), id);
      }
    }

    // Case1: Results only in the "AI Innovations" card.
    let result = await index.searchContents('help me write');
    assertFalse(result.canceled);
    assertGT(result.matchCount, 0);
    assertFalse(result.wasClearSearch);
    assertVisibleViews(['parent'], ['glic']);

    // Case2: Results only in the "Glic" card.
    result = await index.searchContents('takeaways');
    assertFalse(result.canceled);
    assertGT(result.matchCount, 0);
    assertFalse(result.wasClearSearch);
    assertVisibleViews(['glic'], ['parent']);

    // Case3: Results in both "AI Innovations" and "Glic" card.
    result = await index.searchContents('keyboard shortcut');
    assertFalse(result.canceled);
    assertGT(result.matchCount, 0);
    assertFalse(result.wasClearSearch);
    assertVisibleViews(
        [
          'parent',
          'glic',
        ],
        []);
  });

  test('aiModeSearchSectionVisibilityRefresh2026', async function() {
    // With SettingsRefresh2026 disabled, #aiModeSearch is hidden when
    // enableAiModeSearchSetting is false even if the workspace control is
    // enabled.
    loadTimeData.overrideValues({
      settingsRefresh2026: '',
      showAiPage: true,
      enableAiModeSearchSetting: false,
      showGoogleSearchAiModeWorkspaceControl: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(
        !!index.$.viewManager.querySelector('#aiModeSearch[slot=view]'));

    // With SettingsRefresh2026 enabled, #aiModeSearch is hidden when both
    // flags are false.
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showAiPage: true,
      enableAiModeSearchSetting: false,
      showGoogleSearchAiModeWorkspaceControl: false,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetRouterForTesting();
    await createAiPageIndex();
    assertFalse(
        !!index.$.viewManager.querySelector('#aiModeSearch[slot=view]'));

    // With SettingsRefresh2026 enabled, #aiModeSearch is included in default
    // views when only showGoogleSearchAiModeWorkspaceControl is true.
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showAiPage: true,
      enableAiModeSearchSetting: false,
      showGoogleSearchAiModeWorkspaceControl: true,
      aiSettingsSection: AiSettingsSection.GEMINI,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetRouterForTesting();
    await createAiPageIndex();

    Router.getInstance().navigateTo(routes.AI);
    await microtasksFinished();
    assertActiveViews(['aiInfoCard', 'aiModeSearch', 'glic', 'parent']);
  });

  test('InlineCueMenuDataParentViewIdRefresh2026Gemini', async function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI,
      showInlineCueMenuControl: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetRouterForTesting();
    await createAiPageIndex();

    assertTrue(!!index.$.viewManager.querySelector(
        '#inlineCueMenu[slot=view][data-parent-view-id=glic]'));
    assertFalse(!!index.$.viewManager.querySelector(
        '#inlineCueMenu[slot=view][data-parent-view-id=parent]'));
  });

  test('InlineCueMenuDataParentViewIdRefresh2026None', async function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.NONE,
      showInlineCueMenuControl: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetRouterForTesting();
    await createAiPageIndex();

    assertTrue(!!index.$.viewManager.querySelector(
        '#inlineCueMenu[slot=view][data-parent-view-id=parent]'));
    assertFalse(!!index.$.viewManager.querySelector(
        '#inlineCueMenu[slot=view][data-parent-view-id=glic]'));
  });

  test('SearchRefresh2026InlineCueMenu', async function() {
    loadTimeData.overrideValues({
      settingsRefresh2026: 'settings-refresh-2026',
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI,
      showInlineCueMenuControl: true,
    });
    document.documentElement.toggleAttribute('settings-refresh-2026', true);
    resetRouterForTesting();
    await createAiPageIndex();

    const result = await index.searchContents('text actions');
    assertFalse(result.canceled);
    assertGT(result.matchCount, 0);
    assertFalse(result.wasClearSearch);

    const glic =
        index.$.viewManager.querySelector<SettingsGlicPageElement>('#glic');
    assertTrue(!!glic);
    assertTrue(isVisible(glic));
    assertFalse(isVisible(index.$.viewManager.querySelector('#parent')));

    const inlineCueMenuRow = glic.shadowRoot.querySelector('#inlineCueMenuRow');
    assertTrue(!!inlineCueMenuRow);
    assertTrue(!!inlineCueMenuRow.querySelector('.search-bubble'));
  });
});
