// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/lazy_load.js';

import type {AgentInfo, AgentsPageRemote, SettingsAgentsPageElement} from 'chrome://settings/lazy_load.js';
import {agentsBrowserProxyFactory} from 'chrome://settings/lazy_load.js';
import type {CrLinkRowElement} from 'chrome://settings/settings.js';
import {OpenWindowProxyImpl, PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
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
    await agentsBrowserProxy.whenCalled('getAgents');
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
      },
      {
        id: 'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb',
        title: 'Beta',
        iconUrl: null,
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
});
