// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import type {AgentInfo, AgentsPageRemote, CrButtonElement, CrIconButtonElement, CrInputElement, Origin, SettingsAgentsPageElement} from 'chrome://settings/lazy_load.js';
import {agentsBrowserProxyFactory} from 'chrome://settings/lazy_load.js';
import type {CrLinkRowElement, SettingsToggleButtonElement} from 'chrome://settings/settings.js';
import {OpenWindowProxyImpl, PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestAgentsBrowserProxy} from './test_agents_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';

const AUTO_APPROVE_PERMISSIONS_PREF = 'agents.auto_approve_permissions';

const TEST_ICON_DATA_URL =
    'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==';

function getInitialPrefs(): chrome.settingsPrivate.PrefObject[] {
  return [
    {
      key: AUTO_APPROVE_PERMISSIONS_PREF,
      type: chrome.settingsPrivate.PrefType.BOOLEAN,
      value: false,
    },
  ];
}

suite('AgentsPage', function() {
  let subpage: SettingsAgentsPageElement;
  let prefService: PrefService;
  let prefsBrowserProxy: TestPrefsBrowserProxy;
  let agentsBrowserProxy: TestAgentsBrowserProxy;
  let agentsPageRemote: AgentsPageRemote;
  let openWindowProxy: TestOpenWindowProxy;

  setup(async function() {
    prefsBrowserProxy = new TestPrefsBrowserProxy(getInitialPrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    agentsBrowserProxy = new TestAgentsBrowserProxy();
    const {instance, remote} =
        agentsBrowserProxyFactory.createForTest(agentsBrowserProxy);
    agentsBrowserProxyFactory.setInstance(instance);
    agentsPageRemote = remote;

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);
  });

  async function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    subpage = document.createElement('settings-agents-page');
    document.body.appendChild(subpage);
    await Promise.all([
      agentsBrowserProxy.whenCalled('getAgents'),
      agentsBrowserProxy.whenCalled('getOriginLists'),
    ]);
    return microtasksFinished();
  }

  test('autoApprovePermissionsToggle', async () => {
    await createPage();

    const toggle = subpage.shadowRoot.querySelector('settings-toggle-button');
    assertTrue(!!toggle);
    assertFalse(toggle.checked);
    assertFalse(
        prefService.getPref<boolean>(AUTO_APPROVE_PERMISSIONS_PREF).value);

    toggle.click();
    await prefsBrowserProxy.fakeApi.whenCalled('setPref');
    await microtasksFinished();
    assertTrue(toggle.checked);
    assertTrue(
        prefService.getPref<boolean>(AUTO_APPROVE_PERMISSIONS_PREF).value);
    assertTrue(
        prefsBrowserProxy.fakeApi.prefs[AUTO_APPROVE_PERMISSIONS_PREF]!.value);

    prefsBrowserProxy.fakeApi.resetResolver('setPref');
    toggle.click();
    await prefsBrowserProxy.fakeApi.whenCalled('setPref');
    await microtasksFinished();
    assertFalse(toggle.checked);
    assertFalse(
        prefService.getPref<boolean>(AUTO_APPROVE_PERMISSIONS_PREF).value);
    assertFalse(
        prefsBrowserProxy.fakeApi.prefs[AUTO_APPROVE_PERMISSIONS_PREF]!.value);
  });

  test('updatesFromPrefChange', async () => {
    await createPage();

    const toggle = subpage.shadowRoot.querySelector('settings-toggle-button');
    assertTrue(!!toggle);
    assertFalse(toggle.checked);

    prefsBrowserProxy.fakeApi.sendPrefChanges(
        [{key: AUTO_APPROVE_PERMISSIONS_PREF, value: true}]);
    await microtasksFinished();
    assertTrue(toggle.checked);

    prefsBrowserProxy.fakeApi.sendPrefChanges(
        [{key: AUTO_APPROVE_PERMISSIONS_PREF, value: false}]);
    await microtasksFinished();
    assertFalse(toggle.checked);
  });

  test('emptyStateWhenNoAgentsInstalled', async () => {
    agentsBrowserProxy.setAgents([]);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    subpage = document.createElement('settings-agents-page');
    document.body.appendChild(subpage);

    // Before `getAgents()` resolves, neither the list nor the empty state
    // should flash.
    assertFalse(!!subpage.shadowRoot.querySelector('#noAgents'));
    assertFalse(!!subpage.shadowRoot.querySelector('#agentsList'));

    await agentsBrowserProxy.whenCalled('getAgents');
    await microtasksFinished();

    assertTrue(!!subpage.shadowRoot.querySelector('#installedAgentsHeader'));
    assertTrue(!!subpage.shadowRoot.querySelector('#noAgents'));
    assertFalse(!!subpage.shadowRoot.querySelector('#agentsList'));
  });

  test('rendersInstalledAgentsList', async () => {
    const agents: AgentInfo[] = [
      {
        id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
        title: 'Alpha',
        iconUrl: TEST_ICON_DATA_URL,
        tabAccessAllowed: true,
        pinned: true,
      },
      {
        id: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        title: 'Beta',
        iconUrl: null,
        tabAccessAllowed: true,
        pinned: true,
      },
    ];
    agentsBrowserProxy.setAgents(agents);
    await createPage();

    assertFalse(!!subpage.shadowRoot.querySelector('#noAgents'));
    const rows =
        subpage.shadowRoot.querySelectorAll<CrLinkRowElement>('.agent-row');
    assertEquals(2, rows.length);

    // First row: custom image icon, no top separator.
    assertFalse(rows[0]!.classList.contains('hr'));
    assertTrue(rows[0]!.external);
    assertEquals(
        'Alpha', rows[0]!.querySelector('.agent-title')!.textContent.trim());
    const img = rows[0]!.querySelector<HTMLImageElement>('img.agent-icon');
    assertTrue(!!img);
    assertEquals(TEST_ICON_DATA_URL, img.src);
    assertFalse(!!rows[0]!.querySelector('cr-icon.agent-icon'));

    // Second row: fallback extension icon, top separator.
    assertTrue(rows[1]!.classList.contains('hr'));
    assertTrue(rows[1]!.external);
    assertEquals(
        'Beta', rows[1]!.querySelector('.agent-title')!.textContent.trim());
    assertFalse(!!rows[1]!.querySelector('img.agent-icon'));
    assertTrue(!!rows[1]!.querySelector('cr-icon.agent-icon'));
  });

  test('clickingAgentRowOpensExtensionsPage', async () => {
    agentsBrowserProxy.setAgents([
      {
        id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
        title: 'Alpha',
        iconUrl: null,
        tabAccessAllowed: true,
        pinned: true,
      },
    ]);
    await createPage();

    const row =
        subpage.shadowRoot.querySelector<CrLinkRowElement>('.agent-row');
    assertTrue(!!row);
    row.click();

    const openedUrl = await openWindowProxy.whenCalled('openUrl');
    assertEquals(
        'chrome://extensions/?id=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', openedUrl);
  });

  test('updatesListFromOnAgentsChanged', async () => {
    agentsBrowserProxy.setAgents([]);
    await createPage();

    assertTrue(!!subpage.shadowRoot.querySelector('#noAgents'));
    assertFalse(!!subpage.shadowRoot.querySelector('#agentsList'));

    agentsBrowserProxy.setAgents([
      {
        id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
        title: 'Alpha',
        iconUrl: null,
        tabAccessAllowed: true,
        pinned: true,
      },
    ]);
    agentsBrowserProxy.resetResolver('getAgents');
    agentsPageRemote.onAgentsChanged();
    await agentsPageRemote.$.flushForTesting();
    await agentsBrowserProxy.whenCalled('getAgents');
    await microtasksFinished();

    assertFalse(!!subpage.shadowRoot.querySelector('#noAgents'));
    const rows = subpage.shadowRoot.querySelectorAll('.agent-row');
    assertEquals(1, rows.length);
    assertEquals(
        'Alpha', rows[0]!.querySelector('.agent-title')!.textContent.trim());

    agentsBrowserProxy.setAgents([]);
    agentsBrowserProxy.resetResolver('getAgents');
    agentsPageRemote.onAgentsChanged();
    await agentsPageRemote.$.flushForTesting();
    await agentsBrowserProxy.whenCalled('getAgents');
    await microtasksFinished();

    assertTrue(!!subpage.shadowRoot.querySelector('#noAgents'));
    assertFalse(!!subpage.shadowRoot.querySelector('#agentsList'));
  });

  test('tabAccessTogglesArePerAgent', async () => {
    agentsBrowserProxy.setAgents([
      {
        id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
        title: 'Alpha',
        iconUrl: null,
        tabAccessAllowed: true,
        pinned: true,
      },
      {
        id: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        title: 'Beta',
        iconUrl: null,
        tabAccessAllowed: false,
        pinned: true,
      },
    ]);
    await createPage();

    const toggles =
        subpage.shadowRoot.querySelectorAll<SettingsToggleButtonElement>(
            '.tab-access-toggle');
    assertEquals(2, toggles.length);
    const [alpha, beta] = toggles;
    assertTrue(alpha!.checked);
    assertFalse(beta!.checked);
    // The accessible labels tell the toggles apart.
    assertTrue(alpha!.ariaLabel.includes('Alpha'));
    assertTrue(beta!.ariaLabel.includes('Beta'));

    alpha!.click();
    assertDeepEquals(
        ['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', false],
        await agentsBrowserProxy.whenCalled('setTabAccessAllowed'));
    await microtasksFinished();
    assertFalse(alpha!.checked);
    assertFalse(beta!.checked);

    agentsBrowserProxy.resetResolver('setTabAccessAllowed');
    beta!.click();
    assertDeepEquals(
        ['bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb', true],
        await agentsBrowserProxy.whenCalled('setTabAccessAllowed'));
    await microtasksFinished();
    assertFalse(alpha!.checked);
    assertTrue(beta!.checked);

    // The toggles don't trigger the agent's link row.
    assertEquals(0, openWindowProxy.getCallCount('openUrl'));
  });

  test('tabAccessToggleUpdatesFromOnAgentsChanged', async () => {
    const agent: AgentInfo = {
      id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
      title: 'Alpha',
      iconUrl: null,
      tabAccessAllowed: true,
      pinned: true,
    };
    agentsBrowserProxy.setAgents([agent]);
    await createPage();

    const toggle =
        subpage.shadowRoot.querySelector<SettingsToggleButtonElement>(
            '.tab-access-toggle');
    assertTrue(!!toggle);
    assertTrue(toggle.checked);

    for (const tabAccessAllowed of [false, true]) {
      agentsBrowserProxy.setAgents([{...agent, tabAccessAllowed}]);
      agentsBrowserProxy.resetResolver('getAgents');
      agentsPageRemote.onAgentsChanged();
      await agentsPageRemote.$.flushForTesting();
      await agentsBrowserProxy.whenCalled('getAgents');
      await microtasksFinished();
      assertEquals(tabAccessAllowed, toggle.checked);
    }

    // Updates from the browser aren't sent back to it.
    assertEquals(0, agentsBrowserProxy.getCallCount('setTabAccessAllowed'));
  });

  test('pinTogglesArePerAgent', async () => {
    agentsBrowserProxy.setAgents([
      {
        id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
        title: 'Alpha',
        iconUrl: null,
        tabAccessAllowed: true,
        pinned: true,
      },
      {
        id: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        title: 'Beta',
        iconUrl: null,
        tabAccessAllowed: true,
        pinned: false,
      },
    ]);
    await createPage();

    const toggles =
        subpage.shadowRoot.querySelectorAll<SettingsToggleButtonElement>(
            '.pin-toggle');
    assertEquals(2, toggles.length);
    const [alpha, beta] = toggles;
    assertTrue(alpha!.checked);
    assertFalse(beta!.checked);
    assertTrue(alpha!.ariaLabel.includes('Alpha'));
    assertTrue(beta!.ariaLabel.includes('Beta'));

    alpha!.click();
    assertDeepEquals(
        ['aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa', false],
        await agentsBrowserProxy.whenCalled('setAgentPinned'));
    await microtasksFinished();
    assertFalse(alpha!.checked);
    assertFalse(beta!.checked);

    agentsBrowserProxy.resetResolver('setAgentPinned');
    beta!.click();
    assertDeepEquals(
        ['bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb', true],
        await agentsBrowserProxy.whenCalled('setAgentPinned'));
    await microtasksFinished();
    assertFalse(alpha!.checked);
    assertTrue(beta!.checked);

    // The toggles don't trigger the agent's link row.
    assertEquals(0, openWindowProxy.getCallCount('openUrl'));
  });

  test('pinToggleUpdatesFromOnAgentsChanged', async () => {
    const agent: AgentInfo = {
      id: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
      title: 'Alpha',
      iconUrl: null,
      tabAccessAllowed: true,
      pinned: true,
    };
    agentsBrowserProxy.setAgents([agent]);
    await createPage();

    const toggle =
        subpage.shadowRoot.querySelector<SettingsToggleButtonElement>(
            '.pin-toggle');
    assertTrue(!!toggle);
    assertTrue(toggle.checked);

    for (const pinned of [false, true]) {
      agentsBrowserProxy.setAgents([{...agent, pinned}]);
      agentsBrowserProxy.resetResolver('getAgents');
      agentsPageRemote.onAgentsChanged();
      await agentsPageRemote.$.flushForTesting();
      await agentsBrowserProxy.whenCalled('getAgents');
      await microtasksFinished();
      assertEquals(pinned, toggle.checked);
    }

    // Updates from the browser aren't sent back to it.
    assertEquals(0, agentsBrowserProxy.getCallCount('setAgentPinned'));
  });

  test('rendersAndUpdatesOriginLists', async () => {
    await createPage();

    assertTrue(!!subpage.shadowRoot.querySelector('#noAlwaysAllowedOrigins'));
    assertTrue(
        !!subpage.shadowRoot.querySelector('#noAlwaysDisallowedOrigins'));
    assertFalse(
        !!subpage.shadowRoot.querySelector('#alwaysAllowedOriginsList'));
    assertFalse(
        !!subpage.shadowRoot.querySelector('#alwaysDisallowedOriginsList'));

    const allowedOrigin: Origin = {
      scheme: 'https',
      host: 'allowed.example',
      port: 443,
      nonceIfOpaque: null,
    };
    const disallowedOrigin: Origin = {
      scheme: 'http',
      host: 'blocked.example',
      port: 8080,
      nonceIfOpaque: null,
    };
    agentsBrowserProxy.setOriginLists({
      alwaysAllowed: [allowedOrigin],
      alwaysDisallowed: [disallowedOrigin],
    });
    agentsBrowserProxy.resetResolver('getOriginLists');
    agentsPageRemote.onOriginListsChanged();
    await agentsPageRemote.$.flushForTesting();
    await agentsBrowserProxy.whenCalled('getOriginLists');
    await microtasksFinished();

    const allowedRows = subpage.shadowRoot.querySelectorAll(
        '#alwaysAllowedOriginsList .origin-row');
    assertEquals(1, allowedRows.length);
    assertEquals(
        'https://allowed.example',
        allowedRows[0]!.querySelector('.origin-text')!.textContent.trim());

    const disallowedRows = subpage.shadowRoot.querySelectorAll(
        '#alwaysDisallowedOriginsList .origin-row');
    assertEquals(1, disallowedRows.length);
    assertEquals(
        'http://blocked.example:8080',
        disallowedRows[0]!.querySelector('.origin-text')!.textContent.trim());

    // Clicking delete triggers remove calls with the row's Origin.
    allowedRows[0]!.querySelector<CrIconButtonElement>(
                       'cr-icon-button')!.click();
    assertDeepEquals(
        allowedOrigin,
        await agentsBrowserProxy.whenCalled('removeAlwaysAllowedOrigin'));

    disallowedRows[0]!.querySelector<CrIconButtonElement>(
                          'cr-icon-button')!.click();
    assertDeepEquals(
        disallowedOrigin,
        await agentsBrowserProxy.whenCalled('removeAlwaysDisallowedOrigin'));
  });

  test('addsOriginsAndShowsValidationError', async () => {
    await createPage();

    const allowedInput = subpage.shadowRoot.querySelector<CrInputElement>(
        '#alwaysAllowedOriginInput')!;
    const addAllowedButton = subpage.shadowRoot.querySelector<CrButtonElement>(
        '#addAlwaysAllowedButton')!;
    assertTrue(addAllowedButton.disabled);

    // Invalid input keeps text and sets invalid state.
    agentsBrowserProxy.setAddOriginResult(false);
    allowedInput.value = 'not-a-site';
    allowedInput.dispatchEvent(
        new CustomEvent('value-changed', {detail: {value: 'not-a-site'}}));
    await microtasksFinished();
    assertFalse(addAllowedButton.disabled);
    addAllowedButton.click();
    assertEquals(
        'not-a-site',
        await agentsBrowserProxy.whenCalled('addAlwaysAllowedOrigin'));
    await microtasksFinished();
    assertTrue(allowedInput.invalid);
    assertEquals('not-a-site', allowedInput.value);

    // Editing clears invalid state, and valid add clears input.
    agentsBrowserProxy.setAddOriginResult(true);
    agentsBrowserProxy.resetResolver('addAlwaysAllowedOrigin');
    allowedInput.value = 'https://example.com';
    allowedInput.dispatchEvent(new CustomEvent(
        'value-changed', {detail: {value: 'https://example.com'}}));
    await microtasksFinished();
    assertFalse(allowedInput.invalid);
    addAllowedButton.click();
    assertEquals(
        'https://example.com',
        await agentsBrowserProxy.whenCalled('addAlwaysAllowedOrigin'));
    await microtasksFinished();
    assertFalse(allowedInput.invalid);
    assertEquals('', allowedInput.value);

    // Disallowed input supports submitting with Enter.
    const disallowedInput = subpage.shadowRoot.querySelector<CrInputElement>(
        '#alwaysDisallowedOriginInput')!;
    disallowedInput.value = 'https://blocked.example';
    disallowedInput.dispatchEvent(new CustomEvent(
        'value-changed', {detail: {value: 'https://blocked.example'}}));
    await microtasksFinished();
    disallowedInput.dispatchEvent(new KeyboardEvent('keydown', {key: 'Enter'}));
    assertEquals(
        'https://blocked.example',
        await agentsBrowserProxy.whenCalled('addAlwaysDisallowedOrigin'));
    await microtasksFinished();
    assertEquals('', disallowedInput.value);
  });
});
