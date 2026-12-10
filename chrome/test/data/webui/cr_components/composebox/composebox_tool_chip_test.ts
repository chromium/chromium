// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://resources/cr_elements/icons.html.js';
import 'chrome://resources/cr_components/composebox/icons.html.js';
import 'chrome://resources/cr_components/composebox/composebox_tool_chip.js';

import type {ComposeboxToolChipElement} from 'chrome://resources/cr_components/composebox/composebox_tool_chip.js';
import type {CrIconElement} from 'chrome://resources/cr_elements/cr_icon/cr_icon.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {$$, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createToolConfig, MockInputState} from './composebox_test_utils.js';

suite('ComposeboxToolChipTest', () => {
  let toolChip: ComposeboxToolChipElement;

  setup(async () => {
    loadTimeData.resetForTesting({
      useSearchboxConfigIconIds: true,
      deepSearch: 'Deep Search',
      createImages: 'Create Images',
      canvas: 'Canvas',
      removeToolChipAriaLabel: 'Remove $1',
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    toolChip = document.createElement('cr-composebox-tool-chip');
    document.body.appendChild(toolChip);
    await microtasksFinished();
  });

  test('Renders icon defined in toolConfig', async () => {
    toolChip['inputState'] = new MockInputState({
      activeTool: ToolMode.kDeepSearch,
      toolConfigs: [createToolConfig(ToolMode.kDeepSearch, {icon: 94})],
    });
    await microtasksFinished();

    const toolIcon = $$<CrIconElement>(toolChip, '.tool-icon');
    assertTrue(isVisible(toolIcon));
    assertEquals('searchbox_config:94', toolIcon!.icon);
  });

  test('Renders new tool icon defined in toolConfig', async () => {
    toolChip['inputState'] = new MockInputState({
      activeTool: ToolMode.kImageGen,
      toolConfigs: [createToolConfig(ToolMode.kImageGen, {icon: 108})],
    });
    await microtasksFinished();

    const toolIcon = $$<CrIconElement>(toolChip, '.tool-icon');
    assertTrue(isVisible(toolIcon));
    assertEquals('searchbox_config:108', toolIcon!.icon);
  });

  test(
      'Uses searchbox_config:0 when icon is 0 or unspecified in config',
      async () => {
        toolChip['inputState'] = new MockInputState({
          activeTool: ToolMode.kDeepSearch,
          toolConfigs: [createToolConfig(ToolMode.kDeepSearch, {icon: 0})],
        });
        await microtasksFinished();

        const toolIcon = $$<CrIconElement>(toolChip, '.tool-icon');
        assertTrue(isVisible(toolIcon));
        assertEquals('searchbox_config:0', toolIcon!.icon);
      });

  test(
      'Uses searchbox_config:0 when tool is not present in toolConfigs',
      async () => {
        toolChip['inputState'] = new MockInputState({
          activeTool: ToolMode.kDeepSearch,
          toolConfigs: [],
        });
        await microtasksFinished();

        const toolIcon = $$<CrIconElement>(toolChip, '.tool-icon');
        assertTrue(isVisible(toolIcon));
        assertEquals('searchbox_config:0', toolIcon!.icon);
      });

  test(
      'Uses legacy tool icon when useSearchboxConfigIconIds is false',
      async () => {
        loadTimeData.overrideValues({
          useSearchboxConfigIconIds: false,
        });
        toolChip['inputState'] = new MockInputState({
          activeTool: ToolMode.kDeepSearch,
          toolConfigs: [createToolConfig(ToolMode.kDeepSearch, {icon: 94})],
        });
        await microtasksFinished();

        const toolIcon = $$<CrIconElement>(toolChip, '.tool-icon');
        assertTrue(isVisible(toolIcon));
        assertEquals('composebox:travel-explore', toolIcon!.icon);
      });

  test('Uses chipA11yLabel from toolConfig as the aria-label', async () => {
    toolChip['inputState'] = new MockInputState({
      activeTool: ToolMode.kCanvas,
      toolConfigs: [createToolConfig(
          ToolMode.kCanvas,
          {chipA11yLabel: 'Canvas (active), click to remove'})],
    });
    await microtasksFinished();

    const button = $$(toolChip, '#toolEnabledButton');
    assertTrue(!!button);
    assertEquals(
        'Canvas (active), click to remove', button.getAttribute('aria-label'));
  });

  test(
      'Falls back to removeToolChipAriaLabel when chipA11yLabel is empty',
      async () => {
        toolChip['inputState'] = new MockInputState({
          activeTool: ToolMode.kCanvas,
          toolConfigs: [createToolConfig(
              ToolMode.kCanvas, {chipLabel: 'Canvas', chipA11yLabel: ''})],
        });
        await microtasksFinished();

        const button = $$(toolChip, '#toolEnabledButton');
        assertTrue(!!button);
        assertEquals('Remove Canvas', button.getAttribute('aria-label'));
      });

  test('Renders a tool outside the Mojom enum without a config', async () => {
    loadTimeData.overrideValues({useSearchboxConfigIconIds: false});
    const unknownTool: number = 999;
    toolChip['inputState'] = new MockInputState({
      activeTool: unknownTool,
      toolConfigs: [],
    });
    await microtasksFinished();

    assertEquals('', $$<CrIconElement>(toolChip, '.tool-icon')!.icon);
    assertEquals('', $$(toolChip, '.tool-label')!.textContent.trim());
  });

  test(
      'Shows trailing close icon when ancestor has energy-effect-enabled',
      async () => {
        const wrapper = document.createElement('div');
        wrapper.appendChild(toolChip);
        document.body.appendChild(wrapper);
        toolChip.inputState = new MockInputState({
          activeTool: ToolMode.kCanvas,
          toolConfigs: [createToolConfig(ToolMode.kCanvas)],
        });
        await microtasksFinished();

        const leftCloseIcon = $$(toolChip, '#leftCloseIcon');
        const rightCloseIcon = $$(toolChip, '#rightCloseIcon');
        assertTrue(!!leftCloseIcon);
        assertTrue(!!rightCloseIcon);
        assertEquals('block', getComputedStyle(leftCloseIcon).display);
        assertEquals('none', getComputedStyle(rightCloseIcon).display);

        wrapper.setAttribute('energy-effect-enabled', '');
        assertEquals('none', getComputedStyle(leftCloseIcon).display);
        assertEquals('block', getComputedStyle(rightCloseIcon).display);
      });
});
