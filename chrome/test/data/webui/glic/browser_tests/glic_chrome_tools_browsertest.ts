// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// cc_file_path: chrome/browser/glic/host/glic_chrome_tools_browsertest.cc

import {ChromeToolResponseScheduling, ExecuteToolErrorReason, HostCapability} from '/glic/glic_api/glic_api.js';
import type {ChromeTool} from '/glic/glic_api/glic_api.js';

import {ApiTestFixtureBase, assertDefined, assertEquals, assertFalse, assertTrue, assertUndefined, checkDefined, testMain} from './browser_test_base.js';

class GlicChromeToolsDisabledBrowserTest extends ApiTestFixtureBase {
  override async setUpTest() {
    await this.client.waitForFirstOpen();
  }

  async testGetChromeToolsDisabled() {
    const getHostCapabilities = checkDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await getHostCapabilities.call(this.host);
    assertFalse(capabilities.has(HostCapability.CHROME_TOOLS));

    assertUndefined(this.host.tools);
  }
}

class GlicChromeToolsBrowserTest extends ApiTestFixtureBase {
  override async setUpTest() {
    await this.client.waitForFirstOpen();
  }

  async testGetChromeTools() {
    const getHostCapabilities = checkDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await getHostCapabilities.call(this.host);
    assertTrue(capabilities.has(HostCapability.CHROME_TOOLS));

    const toolsAccessor = checkDefined(this.host.tools);
    const toolsHost = checkDefined(toolsAccessor.call(this.host));
    const getChromeTools = checkDefined(toolsHost.getChromeTools);
    const tools = await getChromeTools.call(toolsHost);
    assertDefined(tools);
    assertTrue(tools.length > 0);
    const toolNames = tools.map((t: ChromeTool) => t.name);
    assertTrue(toolNames.includes('open_url'));
  }

  async testExecuteToolNotFound() {
    const toolsAccessor = checkDefined(this.host.tools);
    const toolsHost = checkDefined(toolsAccessor.call(this.host));
    const executeTool = checkDefined(toolsHost.executeTool);
    const result = await executeTool.call(toolsHost, 'nonexistent_tool', '{}');
    assertEquals(result.errorReason, ExecuteToolErrorReason.TOOL_NOT_FOUND);
  }

  async testExecuteToolInvalidArguments() {
    const toolsAccessor = checkDefined(this.host.tools);
    const toolsHost = checkDefined(toolsAccessor.call(this.host));
    const executeTool = checkDefined(toolsHost.executeTool);
    const result =
        await executeTool.call(toolsHost, 'open_url', 'invalid json {{{');
    assertEquals(result.errorReason, ExecuteToolErrorReason.INVALID_ARGUMENTS);
  }

  async testExecuteToolSuccess() {
    const toolsAccessor = checkDefined(this.host.tools);
    const toolsHost = checkDefined(toolsAccessor.call(this.host));
    const executeTool = checkDefined(toolsHost.executeTool);
    const result = await executeTool.call(
        toolsHost, 'open_url',
        JSON.stringify({url: 'https://example.com', new_tab: true}));
    assertUndefined(result.errorReason);
    assertEquals(result.result, '{}');
  }

  async testExecuteToolAfterClosingInitialBrowser() {
    const toolsAccessor = checkDefined(this.host.tools);
    const toolsHost = checkDefined(toolsAccessor.call(this.host));
    const executeTool = checkDefined(toolsHost.executeTool);

    const firstResult = await executeTool.call(
        toolsHost, 'open_url',
        JSON.stringify({url: 'https://example.com', new_tab: true}));
    assertUndefined(firstResult.errorReason);

    await this.advanceToNextStep();

    const secondResult = await executeTool.call(
        toolsHost, 'open_url',
        JSON.stringify({url: 'https://example.org', new_tab: true}));
    assertUndefined(secondResult.errorReason);
    assertEquals(secondResult.result, '{}');
  }

  async testGetChromeToolsUnsupportedOnAndroid() {
    const getHostCapabilities = checkDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await getHostCapabilities.call(this.host);
    assertFalse(capabilities.has(HostCapability.CHROME_TOOLS));
    assertUndefined(this.host.tools);
  }
}

class GlicChromeToolsWakeDisabledBrowserTest extends ApiTestFixtureBase {
  override async setUpTest() {
    await this.client.waitForFirstOpen();
  }

  async testExecuteWakeTransportSessionDisabled() {
    const toolsAccessor = checkDefined(this.host.tools);
    const toolsHost = checkDefined(toolsAccessor.call(this.host));
    const executeTool = checkDefined(toolsHost.executeTool);
    const result = await executeTool.call(
        toolsHost, 'wake_transport_session',
        JSON.stringify({session_id: 'browsertest_session_1'}));
    assertEquals(result.errorReason, ExecuteToolErrorReason.EXECUTION_FAILED);
  }
}

class GlicChromeToolsWakeEnabledBrowserTest extends ApiTestFixtureBase {
  override async setUpTest() {
    await this.client.waitForFirstOpen();
  }

  async testExecuteWakeTransportSessionInvalidArguments() {
    const toolsAccessor = checkDefined(this.host.tools);
    const toolsHost = checkDefined(toolsAccessor.call(this.host));
    const executeTool = checkDefined(toolsHost.executeTool);
    for (const badArgs of ['{invalid', '{}', 'null', '[]', '42']) {
      const result =
          await executeTool.call(toolsHost, 'wake_transport_session', badArgs);
      assertEquals(
          result.errorReason, ExecuteToolErrorReason.INVALID_ARGUMENTS,
          `badArgs=${badArgs}`);
    }
  }

  async testExecuteWakeTransportSessionSuccess() {
    // `wake_transport_session` works even when `HostCapability.CHROME_TOOLS`
    // (`AiOverlayTools`) is disabled, while `getChromeTools()` and dynamic
    // tools remain gated off.
    const getHostCapabilities = checkDefined(this.host.getHostCapabilities);
    const capabilities: Set<HostCapability> =
        await getHostCapabilities.call(this.host);
    assertFalse(capabilities.has(HostCapability.CHROME_TOOLS));

    const toolsAccessor = checkDefined(this.host.tools);
    const toolsHost = checkDefined(toolsAccessor.call(this.host));
    const getChromeTools = checkDefined(toolsHost.getChromeTools);
    assertUndefined(await getChromeTools.call(toolsHost));

    const executeTool = checkDefined(toolsHost.executeTool);
    const chromeToolResult = await executeTool.call(
        toolsHost, 'open_url',
        JSON.stringify({url: 'https://example.com', new_tab: true}));
    assertEquals(
        chromeToolResult.errorReason, ExecuteToolErrorReason.EXECUTION_FAILED);

    const result = await executeTool.call(
        toolsHost, 'wake_transport_session',
        JSON.stringify({session_id: 'browsertest_session_ok'}));
    assertUndefined(result.errorReason);
    assertEquals(result.result, '{}');
    assertEquals(result.scheduling, ChromeToolResponseScheduling.SILENT);
  }
}

const TEST_FIXTURES = [
  GlicChromeToolsDisabledBrowserTest,
  GlicChromeToolsBrowserTest,
  GlicChromeToolsWakeDisabledBrowserTest,
  GlicChromeToolsWakeEnabledBrowserTest,
];

testMain(TEST_FIXTURES);
