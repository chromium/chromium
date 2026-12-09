// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/settings.js';
import 'chrome://settings/lazy_load.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import type {SettingsAgentsPageElement} from 'chrome://settings/lazy_load.js';
import {AgentsBrowserProxyImpl} from 'chrome://settings/lazy_load.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestAgentsBrowserProxy} from './test_agents_browser_proxy.js';

suite('AgentsPage', function() {
  let browserProxy: TestAgentsBrowserProxy;
  let subpage: SettingsAgentsPageElement;

  setup(function() {
    browserProxy = new TestAgentsBrowserProxy();
    AgentsBrowserProxyImpl.setInstance(browserProxy);
  });

  async function createPage() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    subpage = document.createElement('settings-agents-page');
    document.body.appendChild(subpage);
    await browserProxy.whenCalled('getAutoApprovePermissions');
    await microtasksFinished();
  }

  test('autoApprovePermissionsToggle', async () => {
    await createPage();

    const toggle = subpage.shadowRoot.querySelector('settings-toggle-button');
    assertTrue(!!toggle);
    assertFalse(toggle.checked);

    toggle.click();
    assertEquals(
        true, await browserProxy.whenCalled('setAutoApprovePermissions'));
    await microtasksFinished();
    assertTrue(toggle.checked);

    browserProxy.resetResolver('setAutoApprovePermissions');
    toggle.click();
    assertEquals(
        false, await browserProxy.whenCalled('setAutoApprovePermissions'));
    await microtasksFinished();
    assertFalse(toggle.checked);
  });

  test('updatesFromBackendEvent', async () => {
    browserProxy.setGetAutoApprovePermissionsResponse(true);
    await createPage();

    const toggle = subpage.shadowRoot.querySelector('settings-toggle-button');
    assertTrue(!!toggle);
    assertTrue(toggle.checked);

    webUIListenerCallback('agents-auto-approve-permissions-changed', false);
    await microtasksFinished();
    assertFalse(toggle.checked);
  });
});
