// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://webui-test/strings.m.js';
import 'chrome://resources/cr_components/composebox/contextual_action_menu.js';
import 'chrome://resources/cr_components/composebox/composebox_favicon_group.js';

import {SingleTabMenuItemAction, SingleTabType, SmartTabSharingSurface, TabPickerSurface} from 'chrome://resources/cr_components/composebox/common.js';
import type {ComposeboxFaviconGroupElement} from 'chrome://resources/cr_components/composebox/composebox_favicon_group.js';
import type {ContextualActionMenuElement} from 'chrome://resources/cr_components/composebox/contextual_action_menu.js';
import {DEFAULT_FLYOUT_WIDTH_PX, DEFAULT_MAX_MENU_HEIGHT_PX, MIN_MENU_HEIGHT_PX, SHARE_TABS_FLYOUT_GAP_PX, SHARE_TABS_FLYOUT_MAX_HEIGHT_PX, VIEWPORT_BUFFER_PX} from 'chrome://resources/cr_components/composebox/contextual_action_menu.js';
import {MojoPluralStringProxy} from 'chrome://resources/cr_components/search/mojo_plural_string_proxy.js';
import {AnchorAlignment} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {ShowAtConfig} from 'chrome://resources/cr_elements/cr_action_menu/cr_action_menu.js';
import type {CrIconsetElement} from 'chrome://resources/cr_elements/cr_icon/cr_iconset.js';
import {IconsetMap} from 'chrome://resources/cr_elements/cr_icon/iconset_map.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {InputState} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {InputType, ModelMode, ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestPluralStringProxy} from 'chrome://webui-test/test_plural_string_proxy.js';
import {$$, eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {MockInputState} from './composebox_test_utils.js';

function createTabSuggestion(overrides: Partial<TabInfo> = {}): TabInfo {
  return Object.assign(
      {
        tabId: 0,
        title: '',
        url: 'about:blank',
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        isLoading: false,
        recentTab: false,
        lastActive: {internalValue: 0n},
      },
      overrides);
}

function triggerKeyDown(
    element: HTMLElement, key: string, shiftKey: boolean = false) {
  element.dispatchEvent(new KeyboardEvent('keydown', {
    key,
    code: key,
    shiftKey,
    bubbles: true,
    composed: true,
    cancelable: true,
  }));
}

interface InternalContextualActionMenu {
  onWindowBlur_: () => void;
  getSelectedTabs_: () => TabInfo[];
  resetShareTabsFlyout_: () => void;
  updateFlyoutPosition_: () => void;
  scheduleCloseTimer_: () => void;
  metricsSource_: string;
  addTabContext_: (tabInfo: TabInfo) => void;
  deleteTabContext_: (uuid: string) => void;
  readonly closeMenuOnSelect: boolean;
  reapplyPosition_: () => void;
  finalizeMenuOpen_: () => void;
  maybeCloseMenuBasedOnEntrypoint_: () => void;
}

function asInternal(element: ContextualActionMenuElement):
    InternalContextualActionMenu {
  return element as unknown as InternalContextualActionMenu;
}

suite('ContextualActionMenu', () => {
  let actionMenu: ContextualActionMenuElement;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      composeboxFileMaxCount: 10,
      composeboxShowContextMenuTabPreviews: true,
      ShowContextMenuHeaders: true,
      composeboxTabsHeaderEnabled: true,
      contextManagementInComposeboxEnabled: false,
      keepMenuOpenOnTabSelectForRealbox: false,
      composeboxContextMenuEnableTabDeselection: false,
      composeboxSingleTabMenuItemEnabled: false,
      useSearchboxConfigIconIds: true,
      // The Smart Tab Sharing strings are only available in en-US for now.
      stsMegaplusAutomaticallyAddTabsHeader: 'Automatically add tabs',
      stsMegaplusManuallyAddTabsHeader: 'Manually add tabs',
      stsMegaplusCheckedA11yLabel: '$1, checked',
      stsMegaplusTurnOffSharingHint: 'Select to turn off sharing',
      stsMegaplusTurnOnSharingHint: 'Select to turn on sharing',
    });

    const pluralStringProxy = new TestPluralStringProxy();
    MojoPluralStringProxy.setInstance(pluralStringProxy);

    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    Object.assign(actionMenu, {
      fileNum: 0,
      selectedTabIds: new Map(),
      tabSuggestions: [],
      smartTabSharingVisible: false,
      contextManagementInComposeboxEnabled: false,
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();
  });

  test('menu is hidden initially', async () => {
    await microtasksFinished();
    assertFalse(actionMenu.$.menu.open);
  });

  test(
      'Drop shadows on plus menu and flyout match and use elevation 3',
      async () => {
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.contextManagementInComposeboxEnabled = true;
        const tabInfo = createTabSuggestion({
          tabId: 101,
          title: 'Shadow Verification Tab',
          url: 'about:blank/1',
        });
        actionMenu.tabSuggestions = [tabInfo];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        // Verify plus menu drop shadow is elevation 3.
        const expectedElevation3 =
            window.getComputedStyle(document.documentElement)
                .getPropertyValue('--cr-elevation-3')
                .trim();
        const menuShadowVariable = window.getComputedStyle(actionMenu.$.menu)
                                       .getPropertyValue('--cr-menu-shadow')
                                       .trim();
        assertEquals(expectedElevation3, menuShadowVariable);

        const menuDialog = actionMenu.$.menu.getDialog();
        const menuShadow = window.getComputedStyle(menuDialog).boxShadow;
        assertTrue(!!menuShadow && menuShadow !== 'none');

        // Hover over Share Tabs to open flyout.
        const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
        assertTrue(!!trigger);
        trigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();

        // Verify flyout drop shadow matches plus menu drop shadow.
        const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
        assertTrue(!!flyout);
        assertFalse(flyout.hidden);

        const flyoutShadow = window.getComputedStyle(flyout).boxShadow;
        assertEquals(menuShadow, flyoutShadow);

        actionMenu.$.menu.close();
        await microtasksFinished();
      });

  test(
      'Flyout scroll position retained when collapsing flyout, but reset when entire menu closes',
      async () => {
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.contextManagementInComposeboxEnabled = true;
        const tabSuggestions: TabInfo[] = [];
        for (let i = 0; i < 15; i++) {
          tabSuggestions.push(createTabSuggestion({
            tabId: 100 + i,
            title: `Tab ${i}`,
            url: `about:blank/${i}`,
          }));
        }
        actionMenu.tabSuggestions = tabSuggestions;
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
        assertTrue(!!trigger);
        trigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();
        // Wait for the requestAnimationFrame scroll-to-top scheduled by
        // updateFlyoutPosition_() so it does not overwrite scrollTop later.
        await new Promise(resolve => requestAnimationFrame(resolve));

        const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
        assertTrue(!!flyout);
        assertFalse(flyout.hidden);

        flyout.scrollTop = 120;
        assertEquals(120, flyout.scrollTop);

        // Collapse flyout while main menu remains open.
        triggerKeyDown(flyout, 'ArrowLeft');
        await microtasksFinished();
        assertTrue(flyout.hidden);
        // Force style and layout while hidden to verify scrollTop survives a
        // display: none layout pass.
        assertEquals('none', window.getComputedStyle(flyout).display);
        assertEquals(0, flyout.offsetHeight);

        // Reopen flyout and verify scroll position is retained.
        trigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        assertFalse(flyout.hidden);
        assertEquals(120, flyout.scrollTop);

        // Close entire menu.
        const closePromise = eventToPromise('close', actionMenu);
        actionMenu.$.menu.close();
        await closePromise;
        await microtasksFinished();
        assertFalse(actionMenu.$.menu.open);
        assertTrue(flyout.hidden);

        // Reopen entire menu and verify flyout scroll position is reset to 0.
        actionMenu.showAt(actionMenu);
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        trigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();
        await new Promise(resolve => requestAnimationFrame(resolve));
        assertFalse(flyout.hidden);
        assertEquals(0, flyout.scrollTop);

        const finalClosePromise = eventToPromise('close', actionMenu);
        actionMenu.$.menu.close();
        await finalClosePromise;
        await microtasksFinished();
      });

  test(
      'No tabs or tab header displayed when there are no tab suggestions',
      async () => {
        // Arrange & Act.
        actionMenu.tabSuggestions = [];
        actionMenu.showAt(actionMenu);
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        // Assert.
        const tabHeader = $$(actionMenu, '#tabHeader');
        assertFalse(!!tabHeader);
        const items = actionMenu.$.menu.querySelectorAll('.dropdown-item');
        assertEquals(0, items.length);
      });

  test('Shows all allowed tools and models', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools: [ToolMode.kDeepSearch, ToolMode.kImageGen],
      toolConfigs: [
        {
          tool: ToolMode.kDeepSearch,
          menuLabel: 'Deep Search',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
        {
          tool: ToolMode.kImageGen,
          menuLabel: 'Generate Image',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
      ],
      toolsSectionConfig: {header: ''},
      allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
      modelConfigs: [
        {
          model: ModelMode.kGeminiRegular,
          menuLabel: 'Gemini Regular',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
        {
          model: ModelMode.kGeminiPro,
          menuLabel: 'Gemini Pro',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
      ],
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertTrue(!!$$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`));
    assertTrue(!!$$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`));
    assertTrue(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`));
    assertTrue(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`));

    assertEquals(
        'menuitemradio',
        $$(actionMenu,
           `[data-mode="${ToolMode.kDeepSearch}"]`)!.getAttribute('role'));
    assertEquals(
        'menuitemradio',
        $$(actionMenu,
           `[data-model="${ModelMode.kGeminiRegular}"]`)!.getAttribute('role'));
    assertEquals(
        'menuitemradio',
        $$(actionMenu,
           `[data-model="${ModelMode.kGeminiPro}"]`)!.getAttribute('role'));
  });

  test('Hides tools and models not allowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools: [ToolMode.kDeepSearch],
      toolConfigs: [
        {
          tool: ToolMode.kDeepSearch,
          menuLabel: 'Deep Search',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
        {
          tool: ToolMode.kImageGen,
          menuLabel: 'Generate Image',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
      ],
      toolsSectionConfig: {header: ''},
      allowedModels: [ModelMode.kGeminiRegular],
      modelConfigs: [
        {
          model: ModelMode.kGeminiRegular,
          menuLabel: 'Gemini Regular',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
        {
          model: ModelMode.kGeminiPro,
          menuLabel: 'Gemini Pro',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
      ],
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertTrue(!!$$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`));
    assertFalse(!!$$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`));
    assertTrue(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`));
    assertFalse(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`));
  });

  test('Disables disabled tools and models', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools: [ToolMode.kDeepSearch, ToolMode.kImageGen],
      disabledTools: [ToolMode.kImageGen],
      toolConfigs: [
        {
          tool: ToolMode.kDeepSearch,
          menuLabel: 'Deep Search',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
        {
          tool: ToolMode.kImageGen,
          menuLabel: 'Generate Image',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
      ],
      toolsSectionConfig: {header: ''},
      allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
      disabledModels: [ModelMode.kGeminiPro],
      modelConfigs: [
        {
          model: ModelMode.kGeminiRegular,
          menuLabel: 'Gemini Regular',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
        {
          model: ModelMode.kGeminiPro,
          menuLabel: 'Gemini Pro',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
      ],
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const deepSearch =
        $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`) as
        HTMLButtonElement;
    const createImages =
        $$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`) as
        HTMLButtonElement;
    const regularModel =
        $$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`) as
        HTMLButtonElement;
    const thinkingModel =
        $$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`) as
        HTMLButtonElement;

    assertFalse(deepSearch.disabled);
    assertTrue(createImages.disabled);
    assertFalse(regularModel.disabled);
    assertTrue(thinkingModel.disabled);
  });

  test('Shows active model checkmark', async () => {
    actionMenu.inputState = new MockInputState({
      allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
      activeModel: ModelMode.kGeminiPro,
      modelConfigs: [
        {
          model: ModelMode.kGeminiRegular,
          menuLabel: 'Gemini Regular',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
        {
          model: ModelMode.kGeminiPro,
          menuLabel: 'Gemini Pro',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
      ],
      modelSectionConfig: {header: ''},
      toolsSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const regularModel =
        $$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`)!;
    const thinkingModel =
        $$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`)!;

    assertFalse(!!regularModel.querySelector('#model-check'));
    assertTrue(!!thinkingModel.querySelector('#model-check'));

    assertEquals('false', regularModel.getAttribute('aria-checked'));
    assertEquals('true', thinkingModel.getAttribute('aria-checked'));
  });

  test('Renders icon defined in modelConfig', async () => {
    actionMenu.inputState = new MockInputState({
      allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
      modelConfigs: [
        {
          model: ModelMode.kGeminiRegular,
          menuLabel: 'Gemini Regular',
          icon: 107,
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
        },
        {
          model: ModelMode.kGeminiPro,
          menuLabel: 'Gemini Pro',
          icon: 97,
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
        },
      ],
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const regularModelButton =
        $$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`);
    assertTrue(isVisible(regularModelButton));
    const regularIcon = regularModelButton!.querySelector('cr-icon');
    assertTrue(isVisible(regularIcon));
    assertEquals('searchbox_config:107', regularIcon!.getAttribute('icon'));

    const proModelButton =
        $$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`);
    assertTrue(isVisible(proModelButton));
    const proIcon = proModelButton!.querySelector('cr-icon');
    assertTrue(isVisible(proIcon));
    assertEquals('searchbox_config:97', proIcon!.getAttribute('icon'));
  });

  test(
      'Falls back to legacy model icon if icon is 0 or unspecified',
      async () => {
        actionMenu.inputState = new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          modelConfigs: [
            {
              model: ModelMode.kGeminiRegular,
              menuLabel: 'Gemini Regular',
              icon: 0,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
            {
              model: ModelMode.kGeminiPro,
              menuLabel: 'Gemini Pro',
              icon: 0,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
          ],
          modelSectionConfig: {header: ''},
        });
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const regularModelButton =
            $$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`);
        assertTrue(isVisible(regularModelButton));
        const regularIcon = regularModelButton!.querySelector('cr-icon');
        assertTrue(isVisible(regularIcon));
        assertEquals('composebox:acute', regularIcon!.getAttribute('icon'));

        const proModelButton =
            $$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`);
        assertTrue(isVisible(proModelButton));
        const proIcon = proModelButton!.querySelector('cr-icon');
        assertTrue(isVisible(proIcon));
        assertEquals('composebox:timer', proIcon!.getAttribute('icon'));
      });

  test(
      'Uses legacy model icons when useSearchboxConfigIconIds is false',
      async () => {
        loadTimeData.overrideValues({
          useSearchboxConfigIconIds: false,
        });
        actionMenu.inputState = new MockInputState({
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          modelConfigs: [
            {
              model: ModelMode.kGeminiRegular,
              menuLabel: 'Gemini Regular',
              icon: 107,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
            {
              model: ModelMode.kGeminiPro,
              menuLabel: 'Gemini Pro',
              icon: 97,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
          ],
          modelSectionConfig: {header: ''},
        });
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const regularModelButton =
            $$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`);
        assertTrue(isVisible(regularModelButton));
        const regularIcon = regularModelButton!.querySelector('cr-icon');
        assertTrue(isVisible(regularIcon));
        assertEquals('composebox:acute', regularIcon!.getAttribute('icon'));

        const proModelButton =
            $$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`);
        assertTrue(isVisible(proModelButton));
        const proIcon = proModelButton!.querySelector('cr-icon');
        assertTrue(isVisible(proIcon));
        assertEquals('composebox:timer', proIcon!.getAttribute('icon'));
      });

  test('Renders icon defined in toolConfig', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools:
          [ToolMode.kDeepSearch, ToolMode.kImageGen, ToolMode.kCanvas],
      toolConfigs: [
        {
          tool: ToolMode.kDeepSearch,
          menuLabel: 'Deep Search',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          icon: 94,
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
        },
        {
          tool: ToolMode.kImageGen,
          menuLabel: 'Create Images',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          icon: 100,
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
        },
        {
          tool: ToolMode.kCanvas,
          menuLabel: 'Canvas',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          icon: 96,
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
        },
      ],
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const deepSearchButton =
        $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`);
    assertTrue(isVisible(deepSearchButton));
    const deepSearchIcon = deepSearchButton!.querySelector('cr-icon');
    assertTrue(isVisible(deepSearchIcon));
    assertEquals('searchbox_config:94', deepSearchIcon!.getAttribute('icon'));

    const imageGenButton =
        $$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`);
    assertTrue(isVisible(imageGenButton));
    const imageGenIcon = imageGenButton!.querySelector('cr-icon');
    assertTrue(isVisible(imageGenIcon));
    assertEquals('searchbox_config:100', imageGenIcon!.getAttribute('icon'));

    const canvasButton = $$(actionMenu, `[data-mode="${ToolMode.kCanvas}"]`);
    assertTrue(isVisible(canvasButton));
    const canvasIcon = canvasButton!.querySelector('cr-icon');
    assertTrue(isVisible(canvasIcon));
    assertEquals('searchbox_config:96', canvasIcon!.getAttribute('icon'));
  });

  test(
      'Uses searchbox_config:0 when tool icon is 0 or unspecified in config',
      async () => {
        actionMenu.inputState = new MockInputState({
          allowedTools:
              [ToolMode.kDeepSearch, ToolMode.kImageGen, ToolMode.kCanvas],
          toolConfigs: [
            {
              tool: ToolMode.kDeepSearch,
              menuLabel: 'Deep Search',
              disableActiveModelSelection: false,
              chipLabel: '',
              chipA11yLabel: '',
              icon: 0,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
            {
              tool: ToolMode.kImageGen,
              menuLabel: 'Create Images',
              disableActiveModelSelection: false,
              chipLabel: '',
              chipA11yLabel: '',
              icon: 0,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
            {
              tool: ToolMode.kCanvas,
              menuLabel: 'Canvas',
              disableActiveModelSelection: false,
              chipLabel: '',
              chipA11yLabel: '',
              icon: 0,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
          ],
        });
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const deepSearchButton =
            $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`);
        assertTrue(isVisible(deepSearchButton));
        const deepSearchIcon = deepSearchButton!.querySelector('cr-icon');
        assertTrue(isVisible(deepSearchIcon));
        assertEquals(
            'searchbox_config:0', deepSearchIcon!.getAttribute('icon'));

        const imageGenButton =
            $$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`);
        assertTrue(isVisible(imageGenButton));
        const imageGenIcon = imageGenButton!.querySelector('cr-icon');
        assertTrue(isVisible(imageGenIcon));
        assertEquals('searchbox_config:0', imageGenIcon!.getAttribute('icon'));

        const canvasButton =
            $$(actionMenu, `[data-mode="${ToolMode.kCanvas}"]`);
        assertTrue(isVisible(canvasButton));
        const canvasIcon = canvasButton!.querySelector('cr-icon');
        assertTrue(isVisible(canvasIcon));
        assertEquals('searchbox_config:0', canvasIcon!.getAttribute('icon'));
      });

  test(
      'Uses searchbox_config:0 when tool is not present in toolConfigs',
      async () => {
        actionMenu.inputState = new MockInputState({
          allowedTools:
              [ToolMode.kDeepSearch, ToolMode.kImageGen, ToolMode.kCanvas],
          toolConfigs: [],
        });
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const deepSearchButton =
            $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`);
        assertTrue(isVisible(deepSearchButton));
        const deepSearchIcon = deepSearchButton!.querySelector('cr-icon');
        assertTrue(isVisible(deepSearchIcon));
        assertEquals(
            'searchbox_config:0', deepSearchIcon!.getAttribute('icon'));

        const imageGenButton =
            $$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`);
        assertTrue(isVisible(imageGenButton));
        const imageGenIcon = imageGenButton!.querySelector('cr-icon');
        assertTrue(isVisible(imageGenIcon));
        assertEquals('searchbox_config:0', imageGenIcon!.getAttribute('icon'));

        const canvasButton =
            $$(actionMenu, `[data-mode="${ToolMode.kCanvas}"]`);
        assertTrue(isVisible(canvasButton));
        const canvasIcon = canvasButton!.querySelector('cr-icon');
        assertTrue(isVisible(canvasIcon));
        assertEquals('searchbox_config:0', canvasIcon!.getAttribute('icon'));
      });

  test(
      'Uses legacy tool icons when useSearchboxConfigIconIds is false',
      async () => {
        loadTimeData.overrideValues({
          useSearchboxConfigIconIds: false,
        });
        actionMenu.inputState = new MockInputState({
          allowedTools:
              [ToolMode.kDeepSearch, ToolMode.kImageGen, ToolMode.kCanvas],
          toolConfigs: [
            {
              tool: ToolMode.kDeepSearch,
              menuLabel: 'Deep Search',
              disableActiveModelSelection: false,
              chipLabel: '',
              chipA11yLabel: '',
              icon: 94,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
            {
              tool: ToolMode.kImageGen,
              menuLabel: 'Create Images',
              disableActiveModelSelection: false,
              chipLabel: '',
              chipA11yLabel: '',
              icon: 100,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
            {
              tool: ToolMode.kCanvas,
              menuLabel: 'Canvas',
              disableActiveModelSelection: false,
              chipLabel: '',
              chipA11yLabel: '',
              icon: 96,
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
            },
          ],
        });
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const deepSearchButton =
            $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`);
        assertTrue(isVisible(deepSearchButton));
        const deepSearchIcon = deepSearchButton!.querySelector('cr-icon');
        assertTrue(isVisible(deepSearchIcon));
        assertEquals(
            'composebox:travel-explore', deepSearchIcon!.getAttribute('icon'));

        const imageGenButton =
            $$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`);
        assertTrue(isVisible(imageGenButton));
        const imageGenIcon = imageGenButton!.querySelector('cr-icon');
        assertTrue(isVisible(imageGenIcon));
        assertEquals(
            'composebox:nanoBanana-custom', imageGenIcon!.getAttribute('icon'));

        const canvasButton =
            $$(actionMenu, `[data-mode="${ToolMode.kCanvas}"]`);
        assertTrue(isVisible(canvasButton));
        const canvasIcon = canvasButton!.querySelector('cr-icon');
        assertTrue(isVisible(canvasIcon));
        assertEquals(
            'composebox:draft-spark', canvasIcon!.getAttribute('icon'));
      });

  // LINT.IfChange(SearchboxConfigIcons)
  test(
      'searchbox_config icon definitions match composebox icon definitions',
      () => {
        const searchboxConfigIconset =
            IconsetMap.getInstance().get('searchbox_config') as
            CrIconsetElement;
        const composeboxIconset =
            IconsetMap.getInstance().get('composebox') as CrIconsetElement;
        assertTrue(!!searchboxConfigIconset, 'searchbox_config iconset found');
        assertTrue(!!composeboxIconset, 'composebox iconset found');

        const iconMappings: Array<[number, string]> = [
          [93, 'add-photo-alternate'],
          [103, 'drive'],
          [92, 'attach-file'],
          [96, 'draft-spark'],
          [94, 'travel-explore'],
          [102, 'photo-prints'],
          [90, 'autorenew'],
          [91, 'bolt'],
          [97, 'timer'],
          [107, 'acute'],
          [100, 'nanoBanana-custom'],
        ];

        for (const [intId, stringName] of iconMappings) {
          const intIcon = searchboxConfigIconset.createIcon(`${intId}`);
          const strIcon = composeboxIconset.createIcon(stringName);
          assertTrue(
              !!intIcon,
              `Icon for integer ID ${
                  intId} exists in searchbox_config iconset`);
          assertTrue(
              !!strIcon,
              `Icon for string '${stringName}' exists in composebox iconset`);
          assertEquals(
              strIcon.innerHTML, intIcon.innerHTML,
              `SVG content mismatch between searchbox_config:${
                  intId} and composebox:${stringName}`);
        }

        const newToolIconIds = [
          108,
          // <if expr="_google_chrome">
          109,
          // </if>
        ];
        for (const intId of newToolIconIds) {
          const intIcon = searchboxConfigIconset.createIcon(`${intId}`);
          assertTrue(
              !!intIcon,
              `Icon for integer ID ${
                  intId} exists in searchbox_config iconset`);
        }
        // <if expr="_google_chrome">
        const ptmIcon = searchboxConfigIconset.createIcon('109');
        assertTrue(!!ptmIcon);
        assertEquals(
            '//resources/cr_components/searchbox/icons/ptm_tool_light.svg',
            ptmIcon.querySelector('.ptm-tool-light')?.getAttribute('href'));
        assertEquals(
            '//resources/cr_components/searchbox/icons/ptm_tool_dark.svg',
            ptmIcon.querySelector('.ptm-tool-dark')?.getAttribute('href'));
        // </if>
      });
  // LINT.ThenChange(//ui/webui/resources/cr_components/composebox/searchbox_config_icons.html.ts:SearchboxConfigIcons)

  test('Shows active tool checkmark and does not disable it', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools: [ToolMode.kDeepSearch, ToolMode.kImageGen],
      activeTool: ToolMode.kDeepSearch,
      disabledTools: [ToolMode.kDeepSearch],
      toolConfigs: [
        {
          tool: ToolMode.kDeepSearch,
          menuLabel: 'Deep Search',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
        {
          tool: ToolMode.kImageGen,
          menuLabel: 'Generate Image',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: '',
          icon: 0,
        },
      ],
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const deepSearch =
        $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`) as
        HTMLButtonElement;
    const imageGen = $$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`) as
        HTMLButtonElement;

    assertEquals('menuitemradio', deepSearch.getAttribute('role'));
    assertEquals('true', deepSearch.getAttribute('aria-checked'));

    assertEquals('menuitemradio', imageGen.getAttribute('role'));
    assertEquals('false', imageGen.getAttribute('aria-checked'));

    assertFalse(deepSearch.disabled);

    assertTrue(!!deepSearch.querySelector('cr-icon[icon="cr:check"]'));
    assertFalse(!!imageGen.querySelector('cr-icon[icon="cr:check"]'));
  });

  test('Shows image and file upload when allowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kLensImage, InputType.kLensFile],
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertTrue(!!$$(actionMenu, '#imageUpload'));
    assertTrue(!!$$(actionMenu, '#fileUpload'));

    assertEquals(
        'menuitem', $$(actionMenu, '#imageUpload')!.getAttribute('role'));
    assertEquals(
        'menuitem', $$(actionMenu, '#fileUpload')!.getAttribute('role'));
  });

  test('Shows drive when allowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kDrive],
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertTrue(!!$$(actionMenu, '#driveUpload'));
    assertEquals(
        'menuitem', $$(actionMenu, '#driveUpload')!.getAttribute('role'));
  });

  test('Hides image and file upload when not allowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [],
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertFalse(!!$$(actionMenu, '#imageUpload'));
    assertFalse(!!$$(actionMenu, '#fileUpload'));
    assertFalse(!!$$(actionMenu, '#driveUpload'));
  });

  test('Disables image and file upload when disabled', async () => {
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kLensImage, InputType.kLensFile],
      disabledInputTypes: [InputType.kLensImage, InputType.kLensFile],
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const imageUpload = $$(actionMenu, '#imageUpload') as HTMLButtonElement;
    const fileUpload = $$(actionMenu, '#fileUpload') as HTMLButtonElement;

    assertTrue(imageUpload.disabled);
    assertTrue(fileUpload.disabled);
  });

  test('Shows models only when tools are disallowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools: [],
      toolConfigs: [],
      toolsSectionConfig: {header: ''},
      allowedModels: [ModelMode.kGeminiRegular],
      modelConfigs: [{
        model: ModelMode.kGeminiRegular,
        menuLabel: 'Gemini Regular',
        hintText: '',
        aimUrlParams: [],
        menuTooltip: '',
        icon: 0,
      }],
      modelSectionConfig: {header: 'Models'},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertFalse(!!$$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`));
    assertTrue(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`));
    assertTrue(!!$$(actionMenu, '#modelHeader'));
  });

  test('Shows tools only when models are disallowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools: [ToolMode.kDeepSearch],
      toolConfigs: [{
        tool: ToolMode.kDeepSearch,
        menuLabel: 'Deep Search',
        disableActiveModelSelection: false,
        chipLabel: '',
        chipA11yLabel: '',
        hintText: '',
        aimUrlParams: [],
        menuTooltip: '',
        icon: 0,
      }],
      toolsSectionConfig: {header: ''},
      allowedModels: [],
      modelConfigs: [],
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertTrue(!!$$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`));
    assertFalse(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`));
    assertFalse(!!$$(actionMenu, '#modelHeader'));
  });

  test('Handles both tools and models disallowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools: [],
      toolConfigs: [],
      toolsSectionConfig: {header: ''},
      allowedModels: [],
      modelConfigs: [],
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    // Verify no tools are shown.
    assertFalse(!!$$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`));
    assertFalse(!!$$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`));
    assertFalse(!!$$(actionMenu, `[data-mode="${ToolMode.kCanvas}"]`));

    // Verify no models are shown.
    assertFalse(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`));
    assertFalse(
        !!$$(actionMenu, `[data-model="${ModelMode.kGeminiProAutoroute}"]`));
    assertFalse(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`));
    assertFalse(!!$$(actionMenu, '#modelHeader'));

    const menu = actionMenu.$.menu;
    // No separator should be shown if there are no tools/models and no uploads
    const hr = menu.querySelector('hr');
    assertFalse(!!hr);
  });

  test('Handles single tool allowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedTools: [ToolMode.kCanvas],
      toolConfigs: [{
        tool: ToolMode.kCanvas,
        menuLabel: 'Canvas',
        disableActiveModelSelection: false,
        chipLabel: '',
        chipA11yLabel: '',
        hintText: '',
        aimUrlParams: [],
        menuTooltip: '',
        icon: 0,
      }],
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertTrue(!!$$(actionMenu, `[data-mode="${ToolMode.kCanvas}"]`));
    assertFalse(!!$$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`));
  });

  test('Handles single model allowed', async () => {
    actionMenu.inputState = new MockInputState({
      allowedModels: [ModelMode.kGeminiProAutoroute],
      modelConfigs: [{
        model: ModelMode.kGeminiProAutoroute,
        menuLabel: 'Gemini Auto',
        hintText: '',
        aimUrlParams: [],
        menuTooltip: '',
        icon: 0,
      }],
      modelSectionConfig: {header: ''},
      toolsSectionConfig: {header: ''},
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertTrue(
        !!$$(actionMenu, `[data-model="${ModelMode.kGeminiProAutoroute}"]`));
    assertFalse(!!$$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`));
  });

  test('Renders tools and models outside the Mojom enums', async () => {
    loadTimeData.overrideValues({useSearchboxConfigIconIds: false});
    const unknownTool = 999;
    const unknownModel = 999;
    actionMenu.inputState = new MockInputState({
      allowedTools: [unknownTool],
      toolConfigs: [],
      allowedModels: [unknownModel],
      modelConfigs: [],
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    assertTrue(!!$$(actionMenu, `[data-mode="${unknownTool}"]`));
    assertTrue(!!$$(actionMenu, `[data-model="${unknownModel}"]`));
  });

  test('Browser tab suggestions respect allowedInputTypes', async () => {
    // Arrange: Provide tab suggestions but disallow browser tabs in InputState.
    const tabInfo = {
      tabId: 1,
      title: 'Google',
      url: 'about:blank',
      lastActiveTime: {internalValue: 0n},
      showInCurrentTabChip: false,
      showInPreviousTabChip: false,
      isLoading: false,
      recentTab: false,
      lastActive: {internalValue: 0n},
    };
    actionMenu.tabSuggestions = [tabInfo];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [],  // kBrowserTab is missing
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    // Assert: Tab suggestions should not be shown.
    const items = actionMenu.$.menu.querySelectorAll('.dropdown-item');
    assertEquals(0, items.length);
  });

  test('Browser tab suggestions shown when allowed', async () => {
    // Arrange: Provide tab suggestions and allow browser tabs.
    const tabInfo = {
      tabId: 1,
      title: 'Google',
      url: 'about:blank',
      lastActiveTime: {internalValue: 0n},
      showInCurrentTabChip: false,
      showInPreviousTabChip: false,
      isLoading: false,
      recentTab: false,
      lastActive: {internalValue: 0n},
    };
    actionMenu.tabSuggestions = [tabInfo];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    // Assert: Tab suggestions should be shown.
    const items = actionMenu.$.menu.querySelectorAll('.dropdown-item');
    // 1 tab item.
    assertEquals(1, items.length);

    const tabButton = items[0] as HTMLButtonElement;
    assertEquals('menuitemcheckbox', tabButton.getAttribute('role'));
    assertEquals('false', tabButton.getAttribute('aria-checked'));

    // Check with selection.
    actionMenu.selectedTabIds = new Map([[tabInfo.tabId, '1']]);
    await microtasksFinished();
    assertEquals('true', tabButton.getAttribute('aria-checked'));
  });

  test(
      'Browser tab suggestions disabled when input type disabled', async () => {
        // Arrange: Provide tab suggestions, allow browser tabs but also
        // disable them.
        const tabInfo = {
          tabId: 1,
          title: 'Google',
          url: 'about:blank',
          lastActiveTime: {internalValue: 0n},
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        };
        actionMenu.tabSuggestions = [tabInfo];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
          disabledInputTypes: [InputType.kBrowserTab],
          toolsSectionConfig: {header: ''},
          modelSectionConfig: {header: ''},
        });

        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        // Assert: Tab suggestions should be shown (because allowed).
        const items = actionMenu.$.menu.querySelectorAll('.dropdown-item');
        assertEquals(1, items.length);

        const tabButton = items[0] as HTMLButtonElement;
        // And it should be disabled.
        assertTrue(tabButton.disabled);
      });

  test(
      'Browser tab suggestions disabled when they are thread restored',
      async () => {
        actionMenu.remove();
        loadTimeData.overrideValues({
          composeboxContextMenuEnableTabDeselection: false,
        });
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.contextManagementInComposeboxEnabled = true;

        const restoredTab = createTabSuggestion({
          tabId: 1,
          title: 'Restored Tab',
        });
        const suggestionTab = createTabSuggestion({
          tabId: 1,
          title: 'Restored Tab',
        });
        actionMenu.aimThreadRestoredTabs = [restoredTab];
        actionMenu.tabSuggestions = [suggestionTab];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
        const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
        assertTrue(!!trigger);
        assertTrue(!!flyout);

        // Hover to open flyout.
        trigger.dispatchEvent(new PointerEvent('pointerenter'));
        await microtasksFinished();

        const buttons = Array.from(
            flyout.querySelectorAll<HTMLButtonElement>('button.dropdown-item'));
        assertEquals(1, buttons.length);
        assertTrue(buttons[0]!.disabled);
      });

  test('Uses configured menu labels', async () => {
    const toolsHeader = 'Tools Header';
    const deepSearchLabel = 'Custom Deep Search Label';
    const geminiLabel = 'Custom Gemini Label';
    const imageUploadLabel = 'Custom Image Upload Label';

    actionMenu.inputState = new MockInputState({
      allowedTools: [ToolMode.kDeepSearch],
      toolConfigs: [{
        tool: ToolMode.kDeepSearch,
        menuLabel: deepSearchLabel,
        disableActiveModelSelection: false,
        chipLabel: '',
        chipA11yLabel: '',
        hintText: '',
        aimUrlParams: [],
        menuTooltip: '',
        icon: 0,
      }],
      toolsSectionConfig: {header: toolsHeader},
      allowedModels: [ModelMode.kGeminiRegular],
      modelConfigs: [{
        model: ModelMode.kGeminiRegular,
        menuLabel: geminiLabel,
        hintText: '',
        aimUrlParams: [],
        menuTooltip: '',
        icon: 0,
      }],
      modelSectionConfig: {header: ''},
      allowedInputTypes: [InputType.kLensImage],
      inputTypeConfigs: [{
        inputType: InputType.kLensImage,
        menuLabel: imageUploadLabel,
      }],
    });
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const deepSearch = $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`);
    const geminiRegular =
        $$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`);
    const imageUpload = $$(actionMenu, '#imageUpload');

    assertTrue(deepSearch!.textContent.includes(deepSearchLabel));
    assertEquals(
        `${toolsHeader}: ${deepSearchLabel}`,
        deepSearch!.getAttribute('aria-label'));
    assertTrue(geminiRegular!.textContent.includes(geminiLabel));
    assertEquals(`${geminiLabel}`, geminiRegular!.getAttribute('aria-label'));
    assertTrue(imageUpload!.textContent.includes(imageUploadLabel));
  });

  test(
      'Shows tool and model tooltips when config provides them and ' +
          'feature is enabled',
      async () => {
        const deepSearchTooltip = 'Deep search tooltip content';
        const regularModelTooltip = 'Gemini Regular tooltip content';

        actionMenu.contextMenuTooltipsEnabled = true;
        actionMenu.inputState = new MockInputState({
          allowedTools: [ToolMode.kDeepSearch, ToolMode.kImageGen],
          toolConfigs: [
            {
              tool: ToolMode.kDeepSearch,
              menuLabel: 'Deep Search',
              disableActiveModelSelection: false,
              chipLabel: '',
              chipA11yLabel: '',
              hintText: '',
              aimUrlParams: [],
              menuTooltip: deepSearchTooltip,
              icon: 0,
            },
            {
              tool: ToolMode.kImageGen,
              menuLabel: 'Generate Image',
              disableActiveModelSelection: false,
              chipLabel: '',
              chipA11yLabel: '',
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
              icon: 0,
            },
          ],
          toolsSectionConfig: {header: ''},
          allowedModels: [ModelMode.kGeminiRegular, ModelMode.kGeminiPro],
          modelConfigs: [
            {
              model: ModelMode.kGeminiRegular,
              menuLabel: 'Gemini Regular',
              hintText: '',
              aimUrlParams: [],
              menuTooltip: regularModelTooltip,
              icon: 0,
            },
            {
              model: ModelMode.kGeminiPro,
              menuLabel: 'Gemini Pro',
              hintText: '',
              aimUrlParams: [],
              menuTooltip: '',
              icon: 0,
            },
          ],
          modelSectionConfig: {header: ''},
        });

        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const deepSearchEl =
            $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`);
        assertTrue(!!deepSearchEl);
        assertEquals(deepSearchTooltip, deepSearchEl.getAttribute('title'));

        const imageGenEl =
            $$(actionMenu, `[data-mode="${ToolMode.kImageGen}"]`);
        assertTrue(!!imageGenEl);
        assertEquals('', imageGenEl.getAttribute('title') || '');

        const regularModelEl =
            $$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`);
        assertTrue(!!regularModelEl);
        assertEquals(regularModelTooltip, regularModelEl.getAttribute('title'));

        const proModelEl =
            $$(actionMenu, `[data-model="${ModelMode.kGeminiPro}"]`);
        assertTrue(!!proModelEl);
        assertEquals('', proModelEl.getAttribute('title') || '');
      });

  test('Hides tool and model tooltips when feature is disabled', async () => {
    actionMenu.contextMenuTooltipsEnabled = false;
    actionMenu.inputState = new MockInputState({
      allowedTools: [ToolMode.kDeepSearch],
      toolConfigs: [
        {
          tool: ToolMode.kDeepSearch,
          menuLabel: 'Deep Search',
          disableActiveModelSelection: false,
          chipLabel: '',
          chipA11yLabel: '',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: 'Deep search tooltip content',
          icon: 0,
        },
      ],
      allowedModels: [ModelMode.kGeminiRegular],
      modelConfigs: [
        {
          model: ModelMode.kGeminiRegular,
          menuLabel: 'Gemini Regular',
          hintText: '',
          aimUrlParams: [],
          menuTooltip: 'Gemini Regular tooltip content',
          icon: 0,
        },
      ],
    });

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const deepSearchEl =
        $$(actionMenu, `[data-mode="${ToolMode.kDeepSearch}"]`);
    assertTrue(!!deepSearchEl);
    assertEquals('', deepSearchEl.getAttribute('title') || '');

    const regularModelEl =
        $$(actionMenu, `[data-model="${ModelMode.kGeminiRegular}"]`);
    assertTrue(!!regularModelEl);
    assertEquals('', regularModelEl.getAttribute('title') || '');
  });

  test(
      'Shows add tabs tooltip based on selected tabs when tooltips enabled',
      async () => {
        actionMenu.contextManagementInComposeboxEnabled = true;
        actionMenu.contextMenuTooltipsEnabled = true;
        const tabInfo = createTabSuggestion({tabId: 101, title: 'Tab 1'});
        actionMenu.tabSuggestions = [tabInfo];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });

        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const shareTabsTrigger =
            actionMenu.$.menu.querySelector<HTMLButtonElement>(
                '#shareTabsTrigger')!;
        assertTrue(!!shareTabsTrigger);
        assertEquals(
            actionMenu.i18n('addOpenTabsToAskAnything'),
            shareTabsTrigger.getAttribute('title'));

        // Select a tab.
        actionMenu.selectedTabIds = new Map([[101, 'uuid-101']]);
        await microtasksFinished();

        assertEquals(
            actionMenu.i18n('sharingTabsWithGoogle'),
            shareTabsTrigger.getAttribute('title'));
      });

  test('Hides add tabs tooltip when tooltips disabled', async () => {
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.contextMenuTooltipsEnabled = false;
    const tabInfo = createTabSuggestion({tabId: 101, title: 'Tab 1'});
    actionMenu.tabSuggestions = [tabInfo];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const shareTabsTrigger = actionMenu.$.menu.querySelector<HTMLButtonElement>(
        '#shareTabsTrigger')!;
    assertTrue(!!shareTabsTrigger);
    assertEquals('', shareTabsTrigger.getAttribute('title') || '');
  });

  test('Toggling smart tab sharing fires event', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.smartTabSharingVisible = true;
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      {
        tabId: 1,
        title: 'Tab 1',
        url: 'about:blank',
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        isLoading: false,
        recentTab: false,
        lastActive: {internalValue: 0n},
      },
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);

    actionMenu.smartTabSharingActive = true;
    actionMenu.showAt(actionMenu);
    await actionMenu.updateComplete;

    const item = $$(actionMenu, '#smartTabSharingItem');
    assertTrue(!!item);
    assertTrue(!!item.querySelector('.share-tabs-check'));

    let eventDetail: {active: boolean}|null = null;
    actionMenu.addEventListener(
        'smart-tab-sharing-active-changed', (e: Event) => {
          eventDetail = (e as CustomEvent).detail;
        }, {once: true});

    item.click();

    assertTrue(!!eventDetail);
    assertFalse((eventDetail as {active: boolean}).active);
  });

  test('Clicking smart tab sharing row updates UI', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.smartTabSharingVisible = true;
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      {
        tabId: 1,
        title: 'Tab 1',
        url: 'about:blank',
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        isLoading: false,
        recentTab: false,
        lastActive: {internalValue: 0n},
      },
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });

    document.body.appendChild(actionMenu);

    actionMenu.smartTabSharingActive = true;
    actionMenu.showAt(actionMenu);
    await actionMenu.updateComplete;

    const item = $$(actionMenu, '#smartTabSharingItem') as HTMLElement;
    assertTrue(!!item);
    item.click();
    await actionMenu.updateComplete;

    assertFalse(actionMenu.$.menu.open);
  });

  test(
      'Smart tab sharing rows spell out state and hint in their label',
      async () => {
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.smartTabSharingVisible = true;
        actionMenu.contextManagementInComposeboxEnabled = true;
        actionMenu.tabSuggestions = [createTabSuggestion()];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        const label =
            loadTimeData.getString('stsMegaplusShareRelevantOpenTabs');

        actionMenu.smartTabSharingActive = true;
        actionMenu.showAt(actionMenu);
        await actionMenu.updateComplete;
        const checkedItem = $$(actionMenu, '#smartTabSharingItem');
        assertTrue(!!checkedItem);
        assertEquals('menuitem', checkedItem.getAttribute('role'));
        assertFalse(checkedItem.hasAttribute('aria-checked'));
        assertEquals(
            `${label}, checked`, checkedItem.getAttribute('aria-label'));
        assertEquals(
            'Select to turn off sharing',
            checkedItem.getAttribute('aria-description'));

        actionMenu.smartTabSharingActive = false;
        await actionMenu.updateComplete;
        const uncheckedItem = $$(actionMenu, '#smartTabSharingItemFlyout');
        assertTrue(!!uncheckedItem);
        assertEquals('menuitem', uncheckedItem.getAttribute('role'));
        assertFalse(uncheckedItem.hasAttribute('aria-checked'));
        assertFalse(uncheckedItem.hasAttribute('aria-label'));
        assertEquals(
            'Select to turn on sharing',
            uncheckedItem.getAttribute('aria-description'));
      });

  test('AutoRepositionEnabledByDefaultOnSharedWrapper', () => {
    const innerMenu = actionMenu.$.menu;
    assertTrue(innerMenu.hasAttribute('auto-reposition'));
    assertTrue(innerMenu.autoReposition);
  });

  test('AutoRepositionDisabledWhenOptedOut', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.disableAutoReposition = true;
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    const innerMenu = actionMenu.$.menu;
    assertFalse(innerMenu.hasAttribute('auto-reposition'));
    assertFalse(innerMenu.autoReposition);
  });

  test('Share tabs flyout height fits content', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      createTabSuggestion({
        tabId: 1,
        title: 'Tab 1',
      }),
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    assertTrue(!!trigger);
    trigger.dispatchEvent(new PointerEvent('pointerenter'));
    await microtasksFinished();

    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!flyout);
    assertFalse(flyout.hidden);

    // 50 suggestions to ensure content height exceeds window height.
    actionMenu.tabSuggestions = Array(50).fill({
      tabId: 1,
      title: 'Tab',
    });
    await microtasksFinished();

    // Ensure flyout max height scales to align with normal menu and fits in
    // viewport.
    const expectedMaxHeight = Math.max(
        MIN_MENU_HEIGHT_PX,
        Math.min(
            SHARE_TABS_FLYOUT_MAX_HEIGHT_PX,
            window.innerHeight - trigger.getBoundingClientRect().top -
                VIEWPORT_BUFFER_PX));
    assertEquals(expectedMaxHeight, flyout.offsetHeight);
  });

  test('Share tabs flyout repositions on scroll', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      createTabSuggestion({tabId: 1, title: 'Tab 1'}),
      createTabSuggestion({tabId: 2, title: 'Tab 2'}),
      createTabSuggestion({tabId: 3, title: 'Tab 3'}),
    ];

    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    assertTrue(!!trigger);

    trigger.dispatchEvent(new PointerEvent('pointerenter'));
    await microtasksFinished();

    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!flyout);
    assertFalse(flyout.hidden);

    window.dispatchEvent(new Event('scroll'));
    await microtasksFinished();
    assertFalse(flyout.hidden);

    flyout.dispatchEvent(new Event('scroll', {bubbles: true}));
    await microtasksFinished();
    assertFalse(flyout.hidden);
  });

  test(
      'Constrain height if space below plus menu button is < menu height',
      async () => {
        // Arrange: Provide 20 tab suggestions to ensure height exceeds 540px.
        actionMenu.tabSuggestions = Array(20).fill(createTabSuggestion({
          tabId: 1,
          title: 'Tab Item',
        }));
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
          toolsSectionConfig: {header: ''},
          modelSectionConfig: {header: ''},
        });

        // Act.
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        // Assert: Main menu should be open and its height constrained to 540px
        // (or less if viewport is small).
        const dialog = actionMenu.$.menu.getDialog();
        assertTrue(actionMenu.$.menu.open);

        const expectedMaxHeight = Math.max(
            MIN_MENU_HEIGHT_PX,
            Math.min(
                DEFAULT_MAX_MENU_HEIGHT_PX,
                window.innerHeight - VIEWPORT_BUFFER_PX * 2));
        assertEquals(expectedMaxHeight, dialog.offsetHeight);

        const style = window.getComputedStyle(dialog);
        assertEquals('auto', style.overflowY);
        assertTrue(dialog.scrollHeight > dialog.offsetHeight);
      });

  // TODO(crbug.com/512920161): Deflake and reenable this test.
  // <if expr="not (is_linux or is_macosx or is_win or is_chromeos)">
  test('Share tabs flyout keyboard navigation', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      createTabSuggestion({
        tabId: 1,
        title: 'Tab 1',
      }),
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    // Open the main contextual action menu.
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    // Get the trigger button and the flyout container.
    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!trigger);
    assertTrue(!!flyout);
    // Verify that the flyout is hidden initially.
    assertTrue(flyout.hidden);

    triggerKeyDown(trigger, 'ArrowRight');
    await actionMenu.updateComplete;
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    // Assert that the flyout is now visible.
    assertFalse(flyout.hidden);

    // Assert that the keyboard focus has successfully moved to the first button
    // inside the flyout.
    const firstTabItem =
        flyout.querySelector<HTMLElement>('button.dropdown-item')!;

    assertTrue(!!firstTabItem);
    assertEquals(firstTabItem, actionMenu.shadowRoot.activeElement);

    triggerKeyDown(firstTabItem, 'ArrowLeft');
    await actionMenu.updateComplete;
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    assertTrue(flyout.hidden);

    // Assert that the focus is correctly returned to the parent trigger button.
    assertEquals(trigger, actionMenu.shadowRoot.activeElement);
  });

  test(
      'Share tabs flyout keyboard navigation focuses first non-disabled item',
      async () => {
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.contextManagementInComposeboxEnabled = true;
        const tab1 = createTabSuggestion({
          tabId: 1,
          title: 'Tab 1',
        });
        const tab2 = createTabSuggestion({
          tabId: 2,
          title: 'Tab 2',
        });

        actionMenu.tabSuggestions = [tab1, tab2];
        actionMenu.aimThreadRestoredTabs = [tab1];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        // Open the main contextual action menu.
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        // Get the trigger button and the flyout container.
        const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
        const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
        assertTrue(!!trigger);
        assertTrue(!!flyout);

        triggerKeyDown(trigger, 'ArrowRight');
        await actionMenu.updateComplete;
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();

        // Assert that the flyout is now visible.
        assertFalse(flyout.hidden);

        // Assert that the keyboard focus has successfully moved to the second
        // button inside the flyout, because the first is disabled.
        const buttons =
            flyout.querySelectorAll<HTMLButtonElement>('button.dropdown-item');
        assertEquals(2, buttons.length);
        assertTrue(buttons[0]!.disabled);
        assertFalse(buttons[1]!.disabled);

        assertEquals(buttons[1]!, actionMenu.shadowRoot.activeElement);
      });
  // </if>

  test('Tabs counter visibility', async () => {
    actionMenu.showAt(actionMenu);
    await microtasksFinished();
    assertFalse(!!$$(actionMenu, '#shareTabsTrigger'));

    // There is no tab counter if no tabs exist.
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      createTabSuggestion({
        tabId: 1,
        title: 'Tab 1',
      }),
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
      toolsSectionConfig: {header: ''},
      modelSectionConfig: {header: ''},
    });
    actionMenu.selectedTabIds = new Map();
    document.body.appendChild(actionMenu);
    actionMenu.showAt(actionMenu);
    await microtasksFinished();
    const shareTabsTrigger = $$(actionMenu, '#shareTabsTrigger');
    assertTrue(!!shareTabsTrigger);
    // The counter text should not be visible when no tabs are selected.
    assertFalse(shareTabsTrigger.textContent.includes('1'));

    // Show tab counter when one tab is chosen.
    actionMenu.selectedTabIds = new Map([[1, '1']]);
    await microtasksFinished();
    assertTrue(!!shareTabsTrigger.querySelector('.share-tabs-arrow'));

    // No tab counter when no tab is selected.
    actionMenu.selectedTabIds = new Map();
    await microtasksFinished();
    assertFalse(shareTabsTrigger.textContent.includes('1'));
  });

  test(
      'Tabs counter visibility with restored tabs and no suggestions',
      async () => {
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.contextManagementInComposeboxEnabled = true;
        const restoredTab = createTabSuggestion({
          tabId: 1,
          title: 'Restored Tab',
        });
        actionMenu.aimThreadRestoredTabs = [restoredTab];
        actionMenu.tabSuggestions = [restoredTab];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
          toolsSectionConfig: {header: ''},
          modelSectionConfig: {header: ''},
        });
        document.body.appendChild(actionMenu);
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const shareTabsTrigger = $$(actionMenu, '#shareTabsTrigger');
        assertTrue(!!shareTabsTrigger);

        // Since we have restored tabs showing as suggestions, there should be a
        // dropdown arrow.
        assertTrue(!!shareTabsTrigger.querySelector('.share-tabs-arrow'));
      });


  test('Share tabs flyout cycling keyboard navigation', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    const tab1 = createTabSuggestion({
      tabId: 1,
      title: 'Tab 1',
    });
    const tab2 = createTabSuggestion({
      tabId: 2,
      title: 'Tab 2',
    });

    actionMenu.tabSuggestions = [tab1, tab2];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    // Open the main contextual action menu.
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    // Get the trigger button and the flyout container.
    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!trigger);
    assertTrue(!!flyout);

    // Expand the flyout.
    triggerKeyDown(trigger, 'ArrowRight');
    await actionMenu.updateComplete;
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    // Get the focusable items inside the flyout.
    const items = Array.from(
        flyout.querySelectorAll<HTMLElement>('button.dropdown-item'));
    assertEquals(2, items.length);

    const firstItem = items[0]!;
    const secondItem = items[1]!;

    // Focus the first item.
    firstItem.focus();
    assertEquals(firstItem, actionMenu.shadowRoot.activeElement);

    // Press ArrowDown to navigate to the second item.
    triggerKeyDown(firstItem, 'ArrowDown');
    await actionMenu.updateComplete;
    assertEquals(secondItem, actionMenu.shadowRoot.activeElement);

    // Press ArrowDown to navigate back to the first item (cycles through).
    triggerKeyDown(secondItem, 'ArrowDown');
    await actionMenu.updateComplete;
    assertEquals(firstItem, actionMenu.shadowRoot.activeElement);

    // Press ArrowUp to navigate back to the last item (cycles through).
    triggerKeyDown(firstItem, 'ArrowUp');
    await actionMenu.updateComplete;
    assertEquals(secondItem, actionMenu.shadowRoot.activeElement);
  });

  test('Share tabs flyout cycling skips disabled tabs', async () => {
    loadTimeData.overrideValues({
      composeboxFileMaxCount: 2,
    });

    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    const tab1 = createTabSuggestion({
      tabId: 1,
      title: 'Tab 1',
    });
    const tab2 = createTabSuggestion({
      tabId: 2,
      title: 'Tab 2',
    });
    const tab3 = createTabSuggestion({
      tabId: 3,
      title: 'Tab 3',
    });
    const tab4 = createTabSuggestion({
      tabId: 4,
      title: 'Tab 4',
    });

    actionMenu.tabSuggestions = [tab1, tab2, tab3, tab4];
    // Select 2 tabs to reach the limit of 2, so that unselected tabs (2 & 4)
    // are disabled.
    actionMenu.selectedTabIds = new Map([[1, 'uuid1'], [3, 'uuid3']]);
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    // Open the main contextual action menu.
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    // Get the trigger button and the flyout container.
    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!trigger);
    assertTrue(!!flyout);

    // Expand the flyout.
    triggerKeyDown(trigger, 'ArrowRight');
    await actionMenu.updateComplete;
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    // Get all items inside the flyout.
    const buttons = Array.from(
        flyout.querySelectorAll<HTMLButtonElement>('button.dropdown-item'));
    assertEquals(4, buttons.length);
    assertFalse(buttons[0]!.disabled);  // tab1 (selected) -> enabled
    assertTrue(
        buttons[1]!.disabled);  // tab2 (unselected) -> disabled due to limit
    assertFalse(buttons[2]!.disabled);  // tab3 (selected) -> enabled
    assertTrue(
        buttons[3]!.disabled);  // tab4 (unselected) -> disabled due to limit

    const firstItem = buttons[0]!;
    const thirdItem = buttons[2]!;

    // Focus the first enabled item (tab1).
    firstItem.focus();
    assertEquals(firstItem, actionMenu.shadowRoot.activeElement);

    // Press ArrowDown to navigate to the next enabled item (tab3), skipping
    // tab2.
    triggerKeyDown(firstItem, 'ArrowDown');
    await actionMenu.updateComplete;
    assertEquals(thirdItem, actionMenu.shadowRoot.activeElement);

    // Press ArrowDown to navigate/cycle back to the first enabled item (tab1),
    // skipping tab4.
    triggerKeyDown(thirdItem, 'ArrowDown');
    await actionMenu.updateComplete;
    assertEquals(firstItem, actionMenu.shadowRoot.activeElement);

    // Press ArrowUp to navigate/cycle back to the last enabled item (tab3),
    // skipping tab4.
    triggerKeyDown(firstItem, 'ArrowUp');
    await actionMenu.updateComplete;
    assertEquals(thirdItem, actionMenu.shadowRoot.activeElement);
  });

  test('Attached tabs stay deselectable at the input limit', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    const tab1 = createTabSuggestion({tabId: 1, title: 'Tab 1'});
    const tab2 = createTabSuggestion({tabId: 2, title: 'Tab 2'});

    actionMenu.tabSuggestions = [tab1, tab2];
    // Attaching tab1 reaches the limit of one total input. The browser then
    // reports every allowed input type as disabled.
    actionMenu.selectedTabIds = new Map([[1, 'uuid1']]);
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
      disabledInputTypes: [InputType.kBrowserTab],
      maxTotalInputs: 1,
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    // The entry point must stay actionable so the flyout can be opened.
    const trigger = $$<HTMLButtonElement>(actionMenu, '#shareTabsTrigger');
    assertTrue(!!trigger);
    assertTrue(isVisible(trigger));
    assertFalse(trigger.disabled);

    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!flyout);
    triggerKeyDown(trigger, 'ArrowRight');
    await actionMenu.updateComplete;
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    const buttons = Array.from(
        flyout.querySelectorAll<HTMLButtonElement>('button.dropdown-item'));
    assertEquals(2, buttons.length);
    assertFalse(buttons[0]!.disabled);  // tab1 (attached) -> deselectable
    assertTrue(buttons[1]!.disabled);   // tab2 (unattached) -> at the limit

    // Clicking the attached tab removes it from the context.
    const deleteEvent = eventToPromise<CustomEvent<{tabId: number}>>(
        'delete-tab-context', actionMenu);
    buttons[0]!.click();
    const event = await deleteEvent;
    assertEquals(1, event.detail.tabId);
  });

  test('Tab entry point stays disabled when no tabs are attached', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [createTabSuggestion({tabId: 1, title: 'Tab'})];
    actionMenu.selectedTabIds = new Map();
    // Tabs are unavailable for a reason unrelated to the input limit, e.g. the
    // active tool does not support them.
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
      disabledInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const trigger = $$<HTMLButtonElement>(actionMenu, '#shareTabsTrigger');
    assertTrue(!!trigger);
    assertTrue(isVisible(trigger));
    assertTrue(trigger.disabled);
  });

  test('focuses Share Tabs when opening the + menu via keydown', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;

    // Initially, there is no tab data.
    actionMenu.tabSuggestions = [];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab, InputType.kLensImage],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    // Open the menu and wait for it to fully render.
    actionMenu.showAt(actionMenu);
    await actionMenu.updateComplete;
    await new Promise(resolve => setTimeout(resolve, 50));

    // Manually focus imageUpload to simulate the initial fallback state
    // where Share Tabs was missing.
    const imageUpload = $$(actionMenu, '#imageUpload') as HTMLElement;
    imageUpload.focus();
    assertEquals(imageUpload, actionMenu.shadowRoot.activeElement);

    // Simulate the asynchronous return of tab data from the backend.
    actionMenu.tabSuggestions = [
      createTabSuggestion({
        tabId: 1,
        title: 'Tab 1',
      }),
    ];

    await actionMenu.updateComplete;
    await new Promise(resolve => setTimeout(resolve, 50));

    // Assert that our updated logic successfully corrected the focus back to
    // Share Tabs.
    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    assertTrue(!!trigger);
    assertEquals(trigger, actionMenu.shadowRoot.activeElement);
  });

  test(
      'navigates up and down between Share Tabs and other menu items',
      async () => {
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.smartTabSharingVisible = true;
        actionMenu.contextManagementInComposeboxEnabled = true;

        actionMenu.smartTabSharingActive = true;
        actionMenu.tabSuggestions = [];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab, InputType.kLensImage],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await actionMenu.updateComplete;

        asInternal(actionMenu).onWindowBlur_ = () => {};

        const trigger = $$(actionMenu, '#smartTabSharingItem') as HTMLElement;
        const imageUpload = $$(actionMenu, '#imageUpload') as HTMLElement;

        await new Promise(resolve => requestAnimationFrame(resolve));

        trigger.focus();
        assertEquals(trigger, actionMenu.shadowRoot.activeElement);

        triggerKeyDown(trigger, 'ArrowDown');

        await microtasksFinished();

        assertEquals(imageUpload, actionMenu.shadowRoot.activeElement);
      });

  test('Share tabs flyout dynamic repositioning', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      createTabSuggestion({
        tabId: 1,
        title: 'Tab 1',
      }),
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!trigger);
    assertTrue(!!flyout);

    Object.defineProperty(
        flyout, 'offsetWidth', {value: 320, configurable: true});

    // Enough space to the right positions the flyout to the right.
    trigger.getBoundingClientRect = () => {
      return {
        left: 10,
        right: 250,
        top: 100,
        bottom: 132,
        width: 240,
        height: 32,
      } as DOMRect;
    };
    Object.defineProperty(
        window, 'innerWidth', {value: 1000, configurable: true});

    trigger.dispatchEvent(new PointerEvent('pointerenter'));
    await actionMenu.updateComplete;
    await microtasksFinished();

    assertEquals('right', flyout.getAttribute('data-position'));

    // When blocked on the right, enough space to the left positions the flyout
    // to the left.
    trigger.getBoundingClientRect = () => {
      return {
        left: 400,
        right: 640,
        top: 100,
        bottom: 132,
        width: 240,
        height: 32,
      } as DOMRect;
    };
    Object.defineProperty(
        window, 'innerWidth', {value: 800, configurable: true});

    trigger.dispatchEvent(new PointerEvent('pointerenter'));
    await actionMenu.updateComplete;
    await microtasksFinished();

    assertEquals('left', flyout.getAttribute('data-position'));

    // When blocked on both sides in a narrow panel, the flyout positions at the
    // bottom.
    trigger.getBoundingClientRect = () => {
      return {
        left: 10,
        right: 250,
        top: 100,
        bottom: 132,
        width: 240,
        height: 32,
      } as DOMRect;
    };
    Object.defineProperty(
        window, 'innerWidth', {value: 300, configurable: true});

    trigger.dispatchEvent(new PointerEvent('pointerenter'));
    await actionMenu.updateComplete;
    await microtasksFinished();

    assertEquals('bottom', flyout.getAttribute('data-position'));
  });

  test('Share tabs flyout bottom indent', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      createTabSuggestion({tabId: 1, title: 'Tab 1'}),
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!trigger);
    assertTrue(!!flyout);

    Object.defineProperty(
        flyout, 'offsetWidth', {value: 320, configurable: true});

    trigger.getBoundingClientRect = () => {
      return {
        left: 16,
        right: 256,
        top: 100,
        bottom: 132,
        width: 240,
        height: 32,
      } as DOMRect;
    };
    Object.defineProperty(
        window, 'innerWidth', {value: 500, configurable: true});

    trigger.dispatchEvent(new PointerEvent('pointerenter'));
    await actionMenu.updateComplete;
    await microtasksFinished();

    assertEquals('bottom', flyout.getAttribute('data-position'));
    assertEquals(
        '114px', flyout.style.getPropertyValue('--share-tabs-flyout-indent'));
  });

  test('Share tabs flyout uses the screen left of the window', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.useScreenBounds = true;
    actionMenu.tabSuggestions = [
      createTabSuggestion({tabId: 1, title: 'Tab 1'}),
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    // The window sits 400px from the left edge of an 800x800 screen, while
    // `window.innerHeight` is only 60px (like an unbounded location bar host).
    const screenX = Object.getOwnPropertyDescriptor(window, 'screenX');
    const screenY = Object.getOwnPropertyDescriptor(window, 'screenY');
    const innerHeight = Object.getOwnPropertyDescriptor(window, 'innerHeight');
    Object.defineProperty(window, 'screenX', {value: 400, configurable: true});
    Object.defineProperty(window, 'screenY', {value: 0, configurable: true});
    Object.defineProperty(
        window, 'innerHeight', {value: 60, configurable: true});
    Object.defineProperty(
        window.screen, 'availWidth', {value: 800, configurable: true});
    Object.defineProperty(
        window.screen, 'availLeft', {value: 0, configurable: true});
    Object.defineProperty(
        window.screen, 'availHeight', {value: 800, configurable: true});
    Object.defineProperty(
        window.screen, 'availTop', {value: 0, configurable: true});
    try {
      actionMenu.showAt(actionMenu);
      await microtasksFinished();

      const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
      const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
      assertTrue(!!trigger);
      assertTrue(!!flyout);
      Object.defineProperty(
          flyout, 'offsetWidth', {value: 320, configurable: true});

      // 150px of screen to the right of the trigger, 410px to the left.
      trigger.getBoundingClientRect = () => {
        return {
          left: 10,
          right: 250,
          top: 100,
          bottom: 132,
          width: 240,
          height: 32,
        } as DOMRect;
      };

      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();

      assertEquals('left', flyout.getAttribute('data-position'));
      assertTrue(parseInt(flyout.style.maxHeight, 10) > 100);
    } finally {
      if (screenX) {
        Object.defineProperty(window, 'screenX', screenX);
      } else {
        delete (window as {screenX?: number}).screenX;
      }
      if (screenY) {
        Object.defineProperty(window, 'screenY', screenY);
      } else {
        delete (window as {screenY?: number}).screenY;
      }
      if (innerHeight) {
        Object.defineProperty(window, 'innerHeight', innerHeight);
      }
      delete (window.screen as {availWidth?: number}).availWidth;
      delete (window.screen as {availLeft?: number}).availLeft;
      delete (window.screen as {availHeight?: number}).availHeight;
      delete (window.screen as {availTop?: number}).availTop;
    }
  });

  // Puts the top-level window on an 800x800 screen (at (0, 0) by default), with
  // a 60px tall document (like the location bar host), and returns a function
  // that restores the overridden properties.
  function overrideScreenForScreenOriginTest(
      options: {screenX?: number, screenY?: number} = {}): () => void {
    const screenX = Object.getOwnPropertyDescriptor(window, 'screenX');
    const screenY = Object.getOwnPropertyDescriptor(window, 'screenY');
    const innerHeight = Object.getOwnPropertyDescriptor(window, 'innerHeight');
    Object.defineProperty(
        window, 'screenX', {value: options.screenX ?? 0, configurable: true});
    Object.defineProperty(
        window, 'screenY', {value: options.screenY ?? 0, configurable: true});
    Object.defineProperty(
        window, 'innerHeight', {value: 60, configurable: true});
    for (const [name, value] of [
             ['availWidth', 800],
             ['availLeft', 0],
             ['availHeight', 800],
             ['availTop', 0],
    ] as const) {
      Object.defineProperty(window.screen, name, {value, configurable: true});
    }
    return () => {
      for (const [name, descriptor] of [
               ['screenX', screenX],
               ['screenY', screenY],
               ['innerHeight', innerHeight],
      ] as const) {
        if (descriptor) {
          Object.defineProperty(window, name, descriptor);
        } else {
          delete (window as unknown as Record<string, unknown>)[name];
        }
      }
      for (const name
               of ['availWidth', 'availLeft', 'availHeight', 'availTop']) {
        delete (window.screen as unknown as Record<string, unknown>)[name];
      }
    };
  }

  async function createMenuForScreenOriginTest() {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    actionMenu.tabSuggestions = [
      createTabSuggestion({tabId: 1, title: 'Tab 1'}),
    ];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();
  }

  // Opens the share tabs flyout from a trigger 10px to 250px from the left of
  // the document, and returns the flyout.
  async function openShareTabsFlyoutForScreenOriginTest():
      Promise<HTMLElement> {
    actionMenu.showAt(actionMenu);
    await microtasksFinished();
    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(!!trigger);
    assertTrue(!!flyout);
    Object.defineProperty(
        flyout, 'offsetWidth', {value: 320, configurable: true});
    trigger.getBoundingClientRect = () => {
      return {
        left: 10,
        right: 250,
        top: 100,
        bottom: 132,
        width: 240,
        height: 32,
      } as DOMRect;
    };
    trigger.dispatchEvent(new PointerEvent('pointerenter'));
    await microtasksFinished();
    return flyout;
  }

  test('Share tabs flyout uses the screen origin from the host', async () => {
    await createMenuForScreenOriginTest();
    actionMenu.useScreenBounds = true;
    // The document sits at (400, 700) on screen, although its top-level window
    // is at (0, 0).
    actionMenu.screenOrigin = {x: 400, y: 700};
    const restore = overrideScreenForScreenOriginTest();
    try {
      const flyout = await openShareTabsFlyoutForScreenOriginTest();
      // 150px of screen to the right of the trigger, 410px to the left.
      assertEquals('left', flyout.getAttribute('data-position'));
      // The flyout's top is 800px down the screen, at its bottom edge, so it
      // gets the minimum height (`MIN_MENU_HEIGHT_PX`).
      assertEquals('100px', flyout.style.maxHeight);
    } finally {
      restore();
    }
  });

  test('Share tabs flyout falls back to the window origin', async () => {
    await createMenuForScreenOriginTest();
    actionMenu.useScreenBounds = true;
    const restore =
        overrideScreenForScreenOriginTest({screenX: 400, screenY: 700});
    try {
      const flyout = await openShareTabsFlyoutForScreenOriginTest();
      // With `screenOrigin` unset, `window.screenX`/`screenY` place the trigger
      // at (410..650, 800), leaving 150px right, 410px left, and 0px below.
      assertEquals('left', flyout.getAttribute('data-position'));
      assertEquals('100px', flyout.style.maxHeight);
    } finally {
      restore();
    }
  });

  test(
      'Unbounded share tabs flyout uses the screen origin from the host',
      async () => {
        await createMenuForScreenOriginTest();
        const added: string[] = [];
        for (const name of ['showUnboundedElement', 'hideUnboundedElement']) {
          if (!(name in HTMLElement.prototype)) {
            Object.defineProperty(HTMLElement.prototype, name, {
              configurable: true,
              value: () => Promise.resolve(),
            });
            added.push(name);
          }
        }
        actionMenu.unboundedMenuEnabled = true;
        actionMenu.screenOrigin = {x: 400, y: 700};
        await microtasksFinished();
        const restore = overrideScreenForScreenOriginTest();
        try {
          const flyout = await openShareTabsFlyoutForScreenOriginTest();
          assertTrue(actionMenu.$.menu.getDialog().hasAttribute('unbounded'));
          // 150px of screen to the right of the trigger, 410px to the left.
          assertEquals('left', flyout.getAttribute('data-position'));
          // The flyout's top is 800px down the screen, at its bottom edge, so
          // it gets the minimum height (`MIN_MENU_HEIGHT_PX`).
          assertEquals('100px', flyout.style.maxHeight);

          // On a 500px screen at x = 150, neither 100px right nor 160px left
          // fits the 320px flyout, so it drops below and clamps its indent.
          Object.defineProperty(
              window.screen, 'availWidth', {value: 500, configurable: true});
          actionMenu.screenOrigin = {x: 150, y: 0};
          asInternal(actionMenu).updateFlyoutPosition_();
          await microtasksFinished();
          assertEquals('bottom', flyout.getAttribute('data-position'));
          // LTR: 500 - (150 + 10) - 320 - 16 = 4px (vs 114px from screenX = 0).
          assertEquals(
              '4px',
              flyout.style.getPropertyValue('--share-tabs-flyout-indent'));

          actionMenu.dir = 'rtl';
          asInternal(actionMenu).updateFlyoutPosition_();
          await microtasksFinished();
          assertEquals('bottom', flyout.getAttribute('data-position'));
          // RTL: (150 + 250) - 320 - 16 = 64px (vs 0px from screenX = 0).
          assertEquals(
              '64px',
              flyout.style.getPropertyValue('--share-tabs-flyout-indent'));
        } finally {
          restore();
          actionMenu.close();
          for (const name of added) {
            Reflect.deleteProperty(HTMLElement.prototype, name);
          }
        }
      });

  test('Favicon group rendered in action menu', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    const tabInfo = createTabSuggestion({
      tabId: 1,
      title: 'Tab 1',
    });
    actionMenu.tabSuggestions = [tabInfo];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
    });
    actionMenu.selectedTabIds = new Map([[1, '1']]);
    document.body.appendChild(actionMenu);
    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const faviconGroup = $$(actionMenu, 'composebox-favicon-group') as
        ComposeboxFaviconGroupElement;
    assertTrue(!!faviconGroup);
    assertEquals(1, faviconGroup.tabs.length);
  });

  test(
      'Action menu preserves submitted tab state in favicon group',
      async () => {
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.contextManagementInComposeboxEnabled = true;

        const submittedTab = createTabSuggestion({
          tabId: 1,
          title: 'Submitted Tab',
          url: 'https://google.com',
        });
        actionMenu.tabSuggestions = [submittedTab];
        actionMenu.aimThreadRestoredTabs = [submittedTab];

        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });

        document.body.appendChild(actionMenu);
        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const faviconGroup = $$(actionMenu, 'composebox-favicon-group') as
            ComposeboxFaviconGroupElement;
        assertTrue(isVisible(faviconGroup));

        assertTrue(faviconGroup.submittedTabIds.has(1));
        assertEquals(1, faviconGroup.submittedTabIds.size);
      });

  test(
      'Disables uploads and tabs immediately when maxFileCount is reached',
      async () => {
        // Recreate actionMenu with maxFileCount = 1.
        actionMenu.remove();
        loadTimeData.overrideValues({
          composeboxFileMaxCount: 1,
        });
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.fileNum = 1;  // Set fileNum to 1 (limit reached)

        // Provide tab suggestion.
        const tabInfo = createTabSuggestion({
          tabId: 1,
          title: 'Google',
        });
        actionMenu.tabSuggestions = [tabInfo];

        // inputState allows everything and disables nothing.
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [
            InputType.kLensImage,
            InputType.kLensFile,
            InputType.kDrive,
            InputType.kBrowserTab,
          ],
          disabledInputTypes: [],  // Nothing disabled by C++ yet
          toolsSectionConfig: {header: ''},
          modelSectionConfig: {header: ''},
        });

        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        // Verify uploads are disabled.
        const imageUpload = $$(actionMenu, '#imageUpload') as HTMLButtonElement;
        const fileUpload = $$(actionMenu, '#fileUpload') as HTMLButtonElement;
        const driveUpload = $$(actionMenu, '#driveUpload') as HTMLButtonElement;

        assertTrue(imageUpload.disabled);
        assertTrue(fileUpload.disabled);
        assertTrue(driveUpload.disabled);

        // Verify tabs are disabled.
        const tabButton = actionMenu.$.menu.querySelector<HTMLButtonElement>(
            '.suggestion-container button')!;
        assertTrue(isVisible(tabButton));
        assertTrue(tabButton.disabled);
      });

  test(
      'Prefers inputState.maxTotalInputs over composeboxFileMaxCount',
      async () => {
        actionMenu.remove();
        loadTimeData.overrideValues({
          composeboxFileMaxCount: 0,
        });
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.fileNum = 0;

        const tabInfo = createTabSuggestion({
          tabId: 1,
          title: 'Google',
        });
        actionMenu.tabSuggestions = [tabInfo];

        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [
            InputType.kLensImage,
            InputType.kLensFile,
            InputType.kDrive,
            InputType.kBrowserTab,
          ],
          disabledInputTypes: [],
          maxTotalInputs: 10,
          toolsSectionConfig: {header: ''},
          modelSectionConfig: {header: ''},
        });

        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        const imageUpload = $$(actionMenu, '#imageUpload') as HTMLButtonElement;
        const fileUpload = $$(actionMenu, '#fileUpload') as HTMLButtonElement;
        const driveUpload = $$(actionMenu, '#driveUpload') as HTMLButtonElement;

        assertFalse(imageUpload.disabled);
        assertFalse(fileUpload.disabled);
        assertFalse(driveUpload.disabled);

        const tabButton = actionMenu.$.menu.querySelector<HTMLButtonElement>(
            '.suggestion-container button')!;
        assertTrue(isVisible(tabButton));
        assertFalse(tabButton.disabled);
      });

  test(
      'Disables unselected tabs and enable selected tabs if max files reached',
      async () => {
        // Recreate actionMenu with maxFileCount = 1.
        actionMenu.remove();
        loadTimeData.overrideValues({
          composeboxFileMaxCount: 1,
        });
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.fileNum = 1;  // Set fileNum to 1 (limit reached)

        // Provide 2 tab suggestions.
        const tabInfo1 = createTabSuggestion({
          tabId: 1,
          title: 'Google',
        });
        const tabInfo2 = createTabSuggestion({
          tabId: 2,
          title: 'YouTube',
        });
        actionMenu.tabSuggestions = [tabInfo1, tabInfo2];
        // Select tab 1.
        actionMenu.selectedTabIds = new Map([[1, 'uuid-1']]);

        // inputState allows everything and disables nothing.
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [
            InputType.kLensImage,
            InputType.kLensFile,
            InputType.kDrive,
            InputType.kBrowserTab,
          ],
          disabledInputTypes: [],
          toolsSectionConfig: {header: ''},
          modelSectionConfig: {header: ''},
        });

        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await microtasksFinished();

        // Verify tabs items.
        const tabButtons =
            actionMenu.$.menu.querySelectorAll<HTMLButtonElement>(
                '.suggestion-container button');
        assertEquals(2, tabButtons.length);

        const tabButton1 = tabButtons[0]!;  // Tab 1 (Selected)
        const tabButton2 = tabButtons[1]!;  // Tab 2 (Unselected)

        // Tab 1 should be enabled so it can be deselected.
        assertFalse(tabButton1.disabled);

        // Tab 2 should be disabled since the limit is reached.
        assertTrue(tabButton2.disabled);
      });

  test('Share tabs trigger disabled when tab upload disabled', async () => {
    actionMenu.remove();
    actionMenu = document.createElement('cr-composebox-contextual-action-menu');
    actionMenu.contextManagementInComposeboxEnabled = true;
    const tabInfo: TabInfo = {
      tabId: 1,
      title: 'Recent Tab',
      url: 'about:blank',
      showInCurrentTabChip: false,
      showInPreviousTabChip: false,
      isLoading: false,
      recentTab: false,
      lastActive: {internalValue: 0n},
    };
    actionMenu.tabSuggestions = [tabInfo];
    actionMenu.inputState = new MockInputState({
      allowedInputTypes: [InputType.kBrowserTab],
      disabledInputTypes: [InputType.kBrowserTab],
    });
    document.body.appendChild(actionMenu);
    await microtasksFinished();

    actionMenu.showAt(actionMenu);
    await microtasksFinished();

    const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLButtonElement;
    assertTrue(!!trigger);
    assertTrue(trigger.disabled);

    // Hovering should not open the flyout.
    trigger.dispatchEvent(new PointerEvent('pointerenter'));
    await microtasksFinished();

    const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
    assertTrue(flyout.hidden);
  });

  test(
      'Menu closes after tab selection in Realbox if' +
          ' `keepMenuOpenOnTabSelectForRealbox` flag is false',
      async () => {
        loadTimeData.overrideValues({
          keepMenuOpenOnTabSelectForRealbox: false,
        });
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        Object.assign(actionMenu, {
          metricsSource_: 'NewTabPage',
          contextManagementInComposeboxEnabled: true,
        });

        const tabInfo = createTabSuggestion({
          tabId: 1,
          title: 'Tab 1',
        });
        actionMenu.tabSuggestions = [tabInfo];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        Object.assign(actionMenu, {shareTabsFlyoutOpen_: true});
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        const tabButton = actionMenu.$.menu.querySelector<HTMLButtonElement>(
            '.share-tabs-flyout button.dropdown-item')!;
        tabButton.click();
        await microtasksFinished();

        assertFalse(actionMenu.$.menu.open);
      });

  test(
      'Menu stays open after tab selection in Realbox by default', async () => {
        loadTimeData.overrideValues({
          contextManagementInComposeboxEnabled: false,
        });
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        Object.assign(actionMenu, {
          metricsSource_: 'NewTabPage',
        });

        const tabInfo = createTabSuggestion({
          tabId: 1,
          title: 'Tab 1',
        });
        actionMenu.tabSuggestions = [tabInfo];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        const tabButton = actionMenu.$.menu.querySelector<HTMLButtonElement>(
            '.suggestion-container button.dropdown-item')!;
        tabButton.click();
        await microtasksFinished();

        assertTrue(actionMenu.$.menu.open);
      });

  test(
      'Menu stays open after tab selection in Side Panel with multi-tab selection',
      async () => {
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        actionMenu.contextManagementInComposeboxEnabled = true;
        Object.assign(actionMenu, {
          metricsSource_: 'contextual-tasks',
        });

        const tabInfo = createTabSuggestion({
          tabId: 1,
          title: 'Tab 1',
        });
        actionMenu.tabSuggestions = [tabInfo];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        Object.assign(actionMenu, {shareTabsFlyoutOpen_: true});
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        const tabButton = actionMenu.$.menu.querySelector<HTMLButtonElement>(
            '.share-tabs-flyout button.dropdown-item')!;
        tabButton.click();
        await microtasksFinished();

        assertTrue(actionMenu.$.menu.open);
      });

  test(
      'Menu closes when a selected tab is deselected if' +
          ' `keepMenuOpenOnTabSelectForRealbox` is false',
      async () => {
        const tabInfo = createTabSuggestion({
          tabId: 1,
          title: 'Tab 1',
        });
        loadTimeData.overrideValues({
          keepMenuOpenOnTabSelectForRealbox: false,
        });
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        Object.assign(actionMenu, {
          metricsSource_: 'NewTabPage',
          selectedTabIds: new Map([[1, 'some-token']]),
          contextManagementInComposeboxEnabled: true,
        });

        actionMenu.tabSuggestions = [tabInfo];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        Object.assign(actionMenu, {shareTabsFlyoutOpen_: true});
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        const tabButton = actionMenu.$.menu.querySelector<HTMLButtonElement>(
            '.share-tabs-flyout button.dropdown-item')!;
        tabButton.click();
        await microtasksFinished();

        assertFalse(actionMenu.$.menu.open);
      });

  test(
      'Menu stays open when a selected tab is deselected by default',
      async () => {
        const tabInfo = createTabSuggestion({
          tabId: 1,
          title: 'Tab 1',
        });
        loadTimeData.overrideValues({
          contextManagementInComposeboxEnabled: false,
        });
        actionMenu.remove();
        actionMenu =
            document.createElement('cr-composebox-contextual-action-menu');
        Object.assign(actionMenu, {
          metricsSource_: 'NewTabPage',
          selectedTabIds: new Map([[1, 'some-token']]),
        });

        actionMenu.tabSuggestions = [tabInfo];
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        document.body.appendChild(actionMenu);
        await microtasksFinished();

        actionMenu.showAt(actionMenu);
        await microtasksFinished();
        assertTrue(actionMenu.$.menu.open);

        const tabButton = actionMenu.$.menu.querySelector<HTMLButtonElement>(
            '.suggestion-container button.dropdown-item')!;
        tabButton.click();
        await microtasksFinished();

        assertTrue(actionMenu.$.menu.open);
      });

  suite('SingleTabMenuItem', () => {
    let metrics: MetricsTracker;

    setup(() => {
      metrics = fakeMetricsPrivate();
    });

    const recentTab = createTabSuggestion({
      tabId: 1,
      title: 'Recent Tab',
      url: 'about:blank/1',
    });
    const otherTab = createTabSuggestion({
      tabId: 2,
      title: 'Other Tab',
      url: 'about:blank/2',
    });

    async function createMenu(
        enabled: boolean,
        overrides: Partial<ContextualActionMenuElement> = {}) {
      loadTimeData.overrideValues({
        composeboxSingleTabMenuItemEnabled: enabled,
      });
      actionMenu.remove();
      actionMenu =
          document.createElement('cr-composebox-contextual-action-menu');
      Object.assign(actionMenu, {
        contextManagementInComposeboxEnabled: true,
        tabSuggestions: [recentTab, otherTab],
        recentTabId: recentTab.tabId,
        inputState: new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        }),
        ...overrides,
      });
      document.body.appendChild(actionMenu);
      await microtasksFinished();

      actionMenu.showAt(actionMenu);
      await microtasksFinished();
      assertTrue(actionMenu.$.menu.open);
    }

    test('Item hidden when the param is disabled', async () => {
      await createMenu(/*enabled=*/ false);
      assertFalse(!!$$(actionMenu, '#tabHeader'));
      assertFalse(!!$$(actionMenu, '#singleTabItem'));
      assertTrue(!!$$(actionMenu, '#shareTabsTrigger'));
    });

    test('Item rendered above the Add tabs trigger', async () => {
      await createMenu(/*enabled=*/ true);

      const header = $$(actionMenu, '#tabHeader') as HTMLElement;
      assertTrue(!!header);
      assertTrue(isVisible(header));
      assertEquals('Tabs', header.textContent.trim());

      const item = $$(actionMenu, '#singleTabItem') as HTMLButtonElement;
      assertTrue(!!item);
      assertTrue(isVisible(item));
      assertFalse(item.disabled);
      assertEquals('menuitemcheckbox', item.getAttribute('role'));
      assertEquals('false', item.getAttribute('aria-checked'));
      assertEquals(
          recentTab.title,
          item.querySelector('.tab-title')!.textContent.trim());
      assertFalse(!!item.querySelector('.share-tabs-check'));
      const favicon = item.querySelector('cr-composebox-tab-favicon');
      assertTrue(!!favicon);

      // DOM order: header, then item, then the "Add tabs" trigger.
      assertTrue(
          !!(header.compareDocumentPosition(item) &
             Node.DOCUMENT_POSITION_FOLLOWING));
      const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
      assertTrue(!!trigger);
      assertTrue(
          !!(item.compareDocumentPosition(trigger) &
             Node.DOCUMENT_POSITION_FOLLOWING));

      // The flyout still lists the same tab as well.
      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();
      const flyoutItems = actionMenu.shadowRoot.querySelectorAll(
          '.share-tabs-flyout .dropdown-item');
      assertEquals(2, flyoutItems.length);
    });

    test('Header hidden when ShowContextMenuHeaders is false', async () => {
      loadTimeData.overrideValues({ShowContextMenuHeaders: false});
      await createMenu(/*enabled=*/ true);
      assertFalse(!!$$(actionMenu, '#tabHeader'));
      assertTrue(!!$$(actionMenu, '#singleTabItem'));
    });

    test(
        'Header hidden when composeboxTabsHeaderEnabled is false', async () => {
          loadTimeData.overrideValues({composeboxTabsHeaderEnabled: false});
          await createMenu(/*enabled=*/ true, {
            inputState: new MockInputState({
              allowedInputTypes: [InputType.kBrowserTab],
              allowedTools: [ToolMode.kDeepSearch],
              toolsSectionConfig: {header: 'Tools'},
            }),
          });
          assertFalse(isVisible($$(actionMenu, '#tabHeader')));
          assertTrue(isVisible($$(actionMenu, '#singleTabItem')));
          assertTrue(isVisible($$(actionMenu, '#toolHeader')));
        });

    test('Item hidden when the recent tab is not a suggestion', async () => {
      await createMenu(/*enabled=*/ true, {recentTabId: 999});
      assertFalse(!!$$(actionMenu, '#tabHeader'));
      assertFalse(!!$$(actionMenu, '#singleTabItem'));
      assertTrue(!!$$(actionMenu, '#shareTabsTrigger'));
    });

    test('Item follows recentTabId when suggestions update', async () => {
      await createMenu(/*enabled=*/ true);
      let item = $$(actionMenu, '#singleTabItem') as HTMLButtonElement;
      assertEquals('0', item.dataset['index']);

      actionMenu.tabSuggestions = [otherTab, recentTab];
      await microtasksFinished();
      item = $$(actionMenu, '#singleTabItem') as HTMLButtonElement;
      assertEquals('1', item.dataset['index']);
      assertEquals(
          recentTab.title,
          item.querySelector('.tab-title')!.textContent.trim());

      actionMenu.recentTabId = otherTab.tabId;
      await microtasksFinished();
      item = $$(actionMenu, '#singleTabItem') as HTMLButtonElement;
      assertEquals('0', item.dataset['index']);
      assertEquals(
          otherTab.title, item.querySelector('.tab-title')!.textContent.trim());
    });

    test('Click adds the tab as context', async () => {
      await createMenu(/*enabled=*/ true);
      asInternal(actionMenu).metricsSource_ = 'NewTabPage';
      const item = $$(actionMenu, '#singleTabItem') as HTMLButtonElement;
      const whenAdded = eventToPromise<CustomEvent<{
        id: number,
        title: string,
        url: string,
        singleTabType?: SingleTabType,
      }>>('add-tab-context', actionMenu);
      item.click();
      const event = await whenAdded;
      assertEquals(recentTab.tabId, event.detail.id);
      assertEquals(recentTab.title, event.detail.title);
      assertEquals(recentTab.url, event.detail.url);
      assertEquals(SingleTabType.RECENT_TAB, event.detail.singleTabType);

      assertEquals(
          1,
          metrics.count(
              'ContextualSearch.SingleTabMenuItem.Action.NewTabPage',
              SingleTabMenuItemAction.RECENT_TAB_SELECTED));
    });

    test('Shows checkmark and deselects when already selected', async () => {
      await createMenu(/*enabled=*/ true, {
        selectedTabIds: new Map([[recentTab.tabId, 'some-token']]),
      });
      asInternal(actionMenu).metricsSource_ = 'NewTabPage';
      const item = $$(actionMenu, '#singleTabItem') as HTMLButtonElement;
      assertEquals('true', item.getAttribute('aria-checked'));
      assertTrue(!!item.querySelector('.share-tabs-check'));

      const whenDeleted = eventToPromise<CustomEvent<{tabId: number}>>(
          'delete-tab-context', actionMenu);
      item.click();
      const event = await whenDeleted;
      assertEquals(recentTab.tabId, event.detail.tabId);

      assertEquals(
          1,
          metrics.count(
              'ContextualSearch.SingleTabMenuItem.Action.NewTabPage',
              SingleTabMenuItemAction.RECENT_TAB_DESELECTED));
    });

    test('Records CurrentTab slice when clicked in side panel', async () => {
      await createMenu(/*enabled=*/ true, {isSidePanel: true});
      asInternal(actionMenu).metricsSource_ = 'ContextualTasks';
      const item = $$(actionMenu, '#singleTabItem') as HTMLButtonElement;
      const whenAdded = eventToPromise<CustomEvent<{
        singleTabType?: SingleTabType,
      }>>('add-tab-context', actionMenu);
      item.click();
      const event = await whenAdded;
      assertEquals(SingleTabType.CURRENT_TAB, event.detail.singleTabType);

      assertEquals(
          1,
          metrics.count(
              'ContextualSearch.SingleTabMenuItem.Action.ContextualTasks',
              SingleTabMenuItemAction.CURRENT_TAB_SELECTED));

      actionMenu.selectedTabIds = new Map([[recentTab.tabId, 'token']]);
      await microtasksFinished();
      item.click();
      assertEquals(
          1,
          metrics.count(
              'ContextualSearch.SingleTabMenuItem.Action.ContextualTasks',
              SingleTabMenuItemAction.CURRENT_TAB_DESELECTED));
    });

    test(
        'Flyout tab click does not record SingleTabMenuItem metrics',
        async () => {
          await createMenu(/*enabled=*/ true);
          asInternal(actionMenu).metricsSource_ = 'NewTabPage';
          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const flyoutItem =
              actionMenu.shadowRoot.querySelector<HTMLButtonElement>(
                  '.share-tabs-flyout .dropdown-item');
          assertTrue(!!flyoutItem);

          const whenAdded =
              eventToPromise<CustomEvent<{singleTabType?: SingleTabType}>>(
                  'add-tab-context', actionMenu);
          flyoutItem.click();
          const event = await whenAdded;
          assertEquals(undefined, event.detail.singleTabType);
          assertEquals(
              0,
              metrics.count(
                  'ContextualSearch.SingleTabMenuItem.Action.NewTabPage'));
        });

    test('Disabled when tab upload is disabled', async () => {
      await createMenu(/*enabled=*/ true, {
        inputState: new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
          disabledInputTypes: [InputType.kBrowserTab],
        }),
      });
      const item = $$(actionMenu, '#singleTabItem') as HTMLButtonElement;
      assertTrue(!!item);
      assertTrue(item.disabled);
    });

    test('Item hidden while Smart Tab Sharing is active', async () => {
      await createMenu(/*enabled=*/ true, {
        smartTabSharingVisible: true,
        smartTabSharingActive: true,
      });
      assertFalse(!!$$(actionMenu, '#tabHeader'));
      assertFalse(!!$$(actionMenu, '#singleTabItem'));
      assertTrue(!!$$(actionMenu, '#smartTabSharingItem'));
      assertFalse(!!$$(actionMenu, '#shareTabsTrigger'));
    });
  });

  suite('SmartTabSharingTogglePositioning', () => {
    setup(async () => {
      actionMenu.remove();
      actionMenu =
          document.createElement('cr-composebox-contextual-action-menu');
      actionMenu.smartTabSharingVisible = true;
      actionMenu.contextManagementInComposeboxEnabled = true;
      actionMenu.tabSuggestions = [
        createTabSuggestion({
          tabId: 1,
          title: 'Tab 1',
        }),
      ];
      actionMenu.inputState = new MockInputState({
        allowedInputTypes: [InputType.kBrowserTab],
      });
      document.body.appendChild(actionMenu);
      await microtasksFinished();
    });

    test('STS is OFF: Show Add tabs trigger, toggle in flyout', async () => {
      actionMenu.smartTabSharingActive = false;
      actionMenu.showAt(actionMenu);
      await microtasksFinished();
      await actionMenu.updateComplete;

      // Trigger is visible in main menu
      const trigger = $$(actionMenu, '#shareTabsTrigger');
      assertTrue(!!trigger);
      assertTrue(isVisible(trigger));

      // Main menu toggle is NOT visible
      const mainMenuToggle = $$(actionMenu, '#smartTabSharingItem');
      assertFalse(isVisible(mainMenuToggle));

      // Open flyout
      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();
      await actionMenu.updateComplete;

      const flyout = $$(actionMenu, '.share-tabs-flyout');
      assertTrue(!!flyout);
      assertTrue(isVisible(flyout));

      // Toggle is visible in flyout
      const flyoutToggleItem = $$(actionMenu, '#smartTabSharingItemFlyout');
      assertTrue(!!flyoutToggleItem);
      assertTrue(isVisible(flyoutToggleItem));

      assertFalse(!!flyoutToggleItem.querySelector('.share-tabs-check'));
      const icon = flyoutToggleItem.querySelector('cr-icon');
      assertTrue(!!icon);
      assertEquals('composebox:screensaverAuto', icon.getAttribute('icon'));

      // Headers are visible in flyout
      const autoHeader = $$(actionMenu, '#automaticallyAddTabsHeader');
      assertTrue(isVisible(autoHeader));
      assertEquals('true', autoHeader?.getAttribute('aria-hidden'));
      assertEquals('Automatically add tabs', autoHeader?.textContent?.trim());

      const manualHeader = $$(actionMenu, '#manuallyAddTabsHeader');
      assertTrue(isVisible(manualHeader));
      assertEquals('true', manualHeader?.getAttribute('aria-hidden'));
      assertEquals('Manually add tabs', manualHeader?.textContent?.trim());
    });

    test(
        'STS is OFF: no headers when showContextMenuHeaders is false',
        async () => {
          loadTimeData.overrideValues({
            ShowContextMenuHeaders: false,
          });
          actionMenu.remove();
          actionMenu =
              document.createElement('cr-composebox-contextual-action-menu');
          actionMenu.smartTabSharingVisible = true;
          actionMenu.contextManagementInComposeboxEnabled = true;
          actionMenu.tabSuggestions = [
            createTabSuggestion({
              tabId: 1,
              title: 'Tab 1',
            }),
          ];
          actionMenu.inputState = new MockInputState({
            allowedInputTypes: [InputType.kBrowserTab],
          });
          document.body.appendChild(actionMenu);
          await microtasksFinished();

          actionMenu.smartTabSharingActive = false;
          actionMenu.showAt(actionMenu);
          await microtasksFinished();
          await actionMenu.updateComplete;

          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();
          await actionMenu.updateComplete;

          const autoHeader = $$(actionMenu, '#automaticallyAddTabsHeader');
          assertFalse(isVisible(autoHeader));

          const manualHeader = $$(actionMenu, '#manuallyAddTabsHeader');
          assertFalse(isVisible(manualHeader));
        });

    test('STS is ON: Show toggle in main menu, no flyout', async () => {
      actionMenu.smartTabSharingActive = true;
      actionMenu.showAt(actionMenu);
      await microtasksFinished();
      await actionMenu.updateComplete;

      // Main menu toggle is visible
      const mainMenuToggle = $$(actionMenu, '#smartTabSharingItem');
      assertTrue(!!mainMenuToggle);
      assertTrue(isVisible(mainMenuToggle));

      assertTrue(!!mainMenuToggle.querySelector('.share-tabs-check'));
      const icon =
          mainMenuToggle.querySelector('cr-icon:not(.share-tabs-check)');
      assertTrue(!!icon);
      assertEquals('composebox:screensaverAuto', icon.getAttribute('icon'));
      // Trigger is NOT visible
      const trigger = $$(actionMenu, '#shareTabsTrigger');
      assertFalse(isVisible(trigger));
    });

    test('Clicking toggle in flyout closes the menu', async () => {
      actionMenu.smartTabSharingActive = false;
      actionMenu.showAt(actionMenu);
      await microtasksFinished();
      await actionMenu.updateComplete;

      const trigger = $$(actionMenu, '#shareTabsTrigger');
      assertTrue(!!trigger);

      // Open flyout
      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();
      await actionMenu.updateComplete;

      const flyoutToggleItem =
          $$(actionMenu, '#smartTabSharingItemFlyout') as HTMLElement;
      assertTrue(!!flyoutToggleItem);

      // Verify menu is open
      assertTrue(actionMenu.$.menu.open);

      flyoutToggleItem.click();
      await microtasksFinished();

      // Verify menu is now closed!
      assertFalse(actionMenu.$.menu.open);
    });

    test('Clicking toggle in main menu closes the menu', async () => {
      actionMenu.smartTabSharingActive = true;
      actionMenu.showAt(actionMenu);
      await microtasksFinished();
      await actionMenu.updateComplete;

      const mainMenuToggle =
          $$(actionMenu, '#smartTabSharingItem') as HTMLElement;
      assertTrue(!!mainMenuToggle);

      // Verify menu is open
      assertTrue(actionMenu.$.menu.open);

      mainMenuToggle.click();
      await microtasksFinished();

      // Verify menu closes
      assertFalse(actionMenu.$.menu.open);
    });

    test(
        'STS is ON: Show toggle even when suggestions are empty (prevent trapping)',
        async () => {
          actionMenu.smartTabSharingActive = true;
          actionMenu.tabSuggestions = [];
          actionMenu.showAt(actionMenu);
          await microtasksFinished();
          await actionMenu.updateComplete;

          const mainMenuToggle = $$(actionMenu, '#smartTabSharingItem');
          assertTrue(!!mainMenuToggle);
          assertTrue(isVisible(mainMenuToggle));

          const trigger = $$(actionMenu, '#shareTabsTrigger');
          assertFalse(isVisible(trigger));
        });

    test(
        'Flyout divider retains 1px height when tab list overflows max-height',
        async () => {
          actionMenu.smartTabSharingActive = false;
          actionMenu.tabSuggestions = Array.from({length: 12}, (_, i) => {
            return createTabSuggestion({
              tabId: i + 1,
              title: `Tab ${i + 1}`,
            });
          });
          actionMenu.showAt(actionMenu);
          await microtasksFinished();
          await actionMenu.updateComplete;

          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          assertTrue(!!trigger);
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();
          await actionMenu.updateComplete;

          const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
          assertTrue(!!flyout);
          assertTrue(flyout.scrollHeight > flyout.clientHeight);

          const divider = flyout.querySelector('hr');
          assertTrue(!!divider);
          assertEquals(1, divider.offsetHeight);
        });
  });

  suite('getSelectedTabs_', () => {
    test('returns empty array when selected and restored are empty', () => {
      actionMenu.selectedTabIds = new Map();
      actionMenu.aimThreadRestoredTabs = [];
      actionMenu.tabSuggestions = [
        createTabSuggestion({
          tabId: 1,
          title: 'Tab 1',
        }),
      ];
      const selectedTabs = asInternal(actionMenu).getSelectedTabs_();
      assertEquals(0, selectedTabs.length);
    });

    test(
        'returns matched tabs in reverse order of' +
            ' addition to selected and concatenated with restored',
        () => {
          const tab1 = createTabSuggestion({
            tabId: 1,
            title: 'Tab 1',
          });
          const tab2 = createTabSuggestion({
            tabId: 2,
            title: 'Tab 2',
          });
          const tab3 = createTabSuggestion({
            tabId: 3,
            title: 'Tab 3',
          });

          actionMenu.tabSuggestions = [tab1, tab2, tab3];

          actionMenu.contextManagementInComposeboxEnabled = true;
          actionMenu.aimThreadRestoredTabs = [tab1];
          const selectedTabIds = new Map();
          selectedTabIds.set(2, 'token2');
          selectedTabIds.set(3, 'token3');
          actionMenu.selectedTabIds = selectedTabIds;

          const selectedTabs = asInternal(actionMenu).getSelectedTabs_();
          assertEquals(3, selectedTabs.length);
          // Given the displayed tabs are reversed (least to most recent),
          // tab3 should be first, then tab2, and restored tabs are concatenated
          // at the end (tab1).
          assertEquals(tab3, selectedTabs[0]);
          assertEquals(tab2, selectedTabs[1]);
          assertEquals(tab1, selectedTabs[2]);
        });

    test('filters out tab IDs not found in tabSuggestions', () => {
      const tab1 = createTabSuggestion({
        tabId: 1,
        title: 'Tab 1',
      });
      actionMenu.tabSuggestions = [tab1];

      actionMenu.aimThreadRestoredTabs = [];
      const selectedTabIds = new Map();
      selectedTabIds.set(1, 'token1');
      selectedTabIds.set(5, 'token5');
      actionMenu.selectedTabIds = selectedTabIds;

      const selectedTabs = asInternal(actionMenu).getSelectedTabs_();
      // Tab 5 is filtered out because it is not found in tabSuggestions.
      assertEquals(1, selectedTabs.length);
      assertEquals(tab1, selectedTabs[0]);
    });
  });

  suite('Positioning', () => {
    let anchor: HTMLButtonElement;
    let showAtCalls: Array<ShowAtConfig|undefined> = [];
    let originalShowAt: typeof actionMenu.$.menu.showAt;

    setup(() => {
      anchor = document.createElement('button');
      document.body.appendChild(anchor);

      showAtCalls = [];
      originalShowAt = actionMenu.$.menu.showAt.bind(actionMenu.$.menu);
      actionMenu.$.menu.showAt =
          (_anchor: HTMLElement, options?: ShowAtConfig) => {
            showAtCalls.push(options);
            originalShowAt(_anchor, options);
          };
    });

    teardown(() => {
      anchor.remove();
      actionMenu.$.menu.showAt = originalShowAt;
    });

    test('Anchors below the button if space below >= 160px', async () => {
      // Mock window innerHeight
      Object.defineProperty(window, 'innerHeight', {
        value: 800,
        configurable: true,
      });

      // Mock anchor position (rect.bottom = 500px, spaceBelow = 800 - 500 =
      // 300px >= 160px)
      anchor.getBoundingClientRect = () => {
        return {
          bottom: 500,
          top: 450,
          left: 100,
          right: 200,
          width: 100,
          height: 50,
          x: 100,
          y: 450,
        } as DOMRect;
      };

      actionMenu.showAt(anchor);
      await microtasksFinished();

      // showAt is called twice: once for natural measurement, once for
      // finalized positioning.
      assertEquals(2, showAtCalls.length);
      // The second call is the final positioning alignment.
      assertEquals(AnchorAlignment.AFTER_END, showAtCalls[1]!.anchorAlignmentY);
    });

    test('Renders underneath the button when in zero state', async () => {
      // Mock window innerHeight
      Object.defineProperty(window, 'innerHeight', {
        value: 800,
        configurable: true,
      });

      // Suggestions are empty (zero state).
      actionMenu.tabSuggestions = [];

      // Mock anchor position (rect.bottom = 200px, spaceBelow = 800 - 200 =
      // 600px >= 160px)
      anchor.getBoundingClientRect = () => {
        return {
          bottom: 200,
          top: 150,
          left: 100,
          right: 200,
          width: 100,
          height: 50,
          x: 100,
          y: 150,
        } as DOMRect;
      };

      actionMenu.showAt(anchor);
      await microtasksFinished();

      const dialog = actionMenu.$.menu.getDialog();
      const dialogTop = dialog.getBoundingClientRect().top;
      // The top of the dialog should be >= the bottom of the button (200px)
      // to ensure it renders underneath the button.
      assertTrue(dialogTop >= 200);
    });

    test('Anchors above the button if space below < 160px', async () => {
      Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
        value: 144,
        configurable: true,
      });

      // Mock window innerHeight
      Object.defineProperty(window, 'innerHeight', {
        value: 600,
        configurable: true,
      });

      // Mock anchor position (rect.bottom = 500px, spaceBelow = 600 - 500 =
      // 100px < 160px)
      anchor.getBoundingClientRect = () => {
        return {
          bottom: 500,
          top: 450,
          left: 100,
          right: 200,
          width: 100,
          height: 50,
          x: 100,
          y: 450,
        } as DOMRect;
      };

      actionMenu.showAt(anchor);
      await microtasksFinished();

      assertEquals(2, showAtCalls.length);
      assertEquals(
          AnchorAlignment.BEFORE_START, showAtCalls[1]!.anchorAlignmentY);
    });

    test('Reposition is no-op while closed', () => {
      actionMenu.reposition();
      assertEquals(0, showAtCalls.length);
    });

    test(
        'Reposition re-picks placement when viewport space grows', async () => {
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 144,
            configurable: true,
          });
          Object.defineProperty(window, 'innerHeight', {
            value: 600,
            configurable: true,
          });
          anchor.getBoundingClientRect = () => {
            return {
              bottom: 500,
              top: 450,
              left: 100,
              right: 200,
              width: 100,
              height: 50,
              x: 100,
              y: 450,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();
          assertEquals(2, showAtCalls.length);
          assertEquals(
              AnchorAlignment.BEFORE_START, showAtCalls[1]!.anchorAlignmentY);

          Object.defineProperty(window, 'innerHeight', {
            value: 800,
            configurable: true,
          });
          actionMenu.reposition();
          await microtasksFinished();

          assertEquals(4, showAtCalls.length);
          assertEquals(
              AnchorAlignment.AFTER_END, showAtCalls[3]!.anchorAlignmentY);
        });

    test(
        'Anchors to the right if space above and below are both < 362px',
        async () => {
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 380,
            configurable: true,
          });
          Object.defineProperty(window, 'innerHeight', {
            value: 500,
            configurable: true,
          });
          Object.defineProperty(window, 'innerWidth', {
            value: 1000,
            configurable: true,
          });

          anchor.getBoundingClientRect = () => {
            return {
              bottom: 300,
              top: 250,
              left: 100,
              right: 200,
              width: 100,
              height: 50,
              x: 100,
              y: 250,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();

          assertEquals(2, showAtCalls.length);
          assertEquals(
              AnchorAlignment.AFTER_END, showAtCalls[1]!.anchorAlignmentX);
          assertEquals(
              AnchorAlignment.AFTER_START, showAtCalls[1]!.anchorAlignmentY);
        });

    test(
        'Anchors to the right if space above is enough for menu but not for menu + buffer',
        async () => {
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 380,
            configurable: true,
          });
          Object.defineProperty(window, 'innerHeight', {
            value: 500,
            configurable: true,
          });
          Object.defineProperty(window, 'innerWidth', {
            value: 1000,
            configurable: true,
          });

          anchor.getBoundingClientRect = () => {
            return {
              bottom: 440,
              top: 390,
              left: 100,
              right: 200,
              width: 100,
              height: 50,
              x: 100,
              y: 390,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();

          assertEquals(2, showAtCalls.length);
          assertEquals(
              AnchorAlignment.AFTER_END, showAtCalls[1]!.anchorAlignmentX);
          assertEquals(
              AnchorAlignment.AFTER_START, showAtCalls[1]!.anchorAlignmentY);
        });

    test(
        'Anchors to the right of the icon even when favicon coins are present',
        async () => {
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 380,
            configurable: true,
          });
          Object.defineProperty(window, 'innerHeight', {
            value: 500,
            configurable: true,
          });
          Object.defineProperty(window, 'innerWidth', {
            value: 1000,
            configurable: true,
          });

          const mockIcon = document.createElement('div');
          mockIcon.id = 'entrypointIcon';
          mockIcon.getBoundingClientRect = () => {
            return {
              bottom: 290,
              top: 260,
              left: 100,
              right: 130,
              width: 30,
              height: 30,
              x: 100,
              y: 260,
            } as DOMRect;
          };
          anchor.appendChild(mockIcon);

          anchor.getBoundingClientRect = () => {
            return {
              bottom: 300,
              top: 250,
              left: 100,
              right: 250,
              width: 150,
              height: 50,
              x: 100,
              y: 250,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();

          assertEquals(2, showAtCalls.length);
          assertEquals(
              AnchorAlignment.AFTER_END, showAtCalls[1]!.anchorAlignmentX);
          assertEquals(
              AnchorAlignment.AFTER_START, showAtCalls[1]!.anchorAlignmentY);
          assertEquals(100, showAtCalls[1]!.left);
          assertEquals(30, showAtCalls[1]!.width);

          mockIcon.remove();
        });

    test(
        'Does not anchor to the right if obstructed by voice/lens buttons',
        async () => {
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 380,
            configurable: true,
          });
          const mockSearchbox = document.createElement('ntp-searchbox');
          const shadowRoot = mockSearchbox.attachShadow({mode: 'open'});

          const mockVoiceButton = document.createElement('button');
          mockVoiceButton.id = 'voiceSearchButton';
          mockVoiceButton.getBoundingClientRect = () => {
            return {
              left: 350,
              width: 40,
              height: 40,
              top: 255,
              bottom: 295,
            } as DOMRect;
          };
          shadowRoot.appendChild(mockVoiceButton);

          shadowRoot.appendChild(anchor);
          document.body.appendChild(mockSearchbox);

          Object.defineProperty(window, 'innerHeight', {
            value: 500,
            configurable: true,
          });
          Object.defineProperty(window, 'innerWidth', {
            value: 1000,
            configurable: true,
          });

          anchor.getBoundingClientRect = () => {
            return {
              bottom: 240,
              top: 190,
              left: 100,
              right: 200,
              width: 100,
              height: 50,
              x: 100,
              y: 190,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();

          mockSearchbox.remove();

          assertEquals(2, showAtCalls.length);
          assertEquals(
              AnchorAlignment.AFTER_START, showAtCalls[1]!.anchorAlignmentX);
          assertEquals(
              AnchorAlignment.AFTER_END, showAtCalls[1]!.anchorAlignmentY);
        });

    test('Does not overlap the button when anchoring from above', async () => {
      // Mock window innerHeight
      Object.defineProperty(window, 'innerHeight', {
        value: 450,
        configurable: true,
      });

      actionMenu.inputState = new MockInputState({
        allowedInputTypes: [InputType.kBrowserTab],
      });

      // Provide 10 tab suggestions so the natural height is larger than 354px.
      const origWidth = window.innerWidth;
      Object.defineProperty(window, 'innerWidth', {
        value: 300,
        configurable: true,
      });
      actionMenu.tabSuggestions = Array(10).fill({
        tabId: 1,
        title: 'Tab Item',
        url: {url: 'about:blank'},
        lastActiveTime: {internalValue: 0n},
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        isLoading: false,
        recentTab: false,
        lastActive: {internalValue: 0n},
      });

      // Mock anchor position (rect.bottom = 410px, spaceBelow = 450
      // - 410 = 40px < 160px) spaceAbove = rect.top = 370px.
      // maxHeight = 370 - 16 (buffer) = 354px.
      anchor.getBoundingClientRect = () => {
        return {
          bottom: 410,
          top: 370,
          left: 100,
          right: 200,
          width: 100,
          height: 40,
          x: 100,
          y: 370,
        } as DOMRect;
      };

      await microtasksFinished();
      actionMenu.showAt(anchor);
      await microtasksFinished();

      const dialog = actionMenu.$.menu.getDialog();
      // The bottom of the dialog should be <= (higher than) the top of the
      // button (370px) to prevent overlap.
      const dialogBottom = dialog.getBoundingClientRect().bottom;
      assertTrue(dialogBottom <= 370);
      Object.defineProperty(window, 'innerWidth', {
        value: origWidth,
        configurable: true,
      });
    });

    test(
        'Does not overlap the button when suggestions load asynchronously' +
            ' after and grows the menu.',
        async () => {
          // Mock window innerHeight
          Object.defineProperty(window, 'innerHeight', {
            value: 450,
            configurable: true,
          });

          actionMenu.inputState = new MockInputState({
            allowedInputTypes: [InputType.kBrowserTab],
          });

          // Suggestions are initially empty.
          actionMenu.tabSuggestions = [];

          // Mock anchor position (rect.bottom = 410px, spaceBelow = 450
          // - 410 = 40px < 160px) spaceAbove = rect.top = 370px.
          // maxHeight = 370 - 16 (buffer) = 354px.
          anchor.getBoundingClientRect = () => {
            return {
              bottom: 410,
              top: 370,
              left: 100,
              right: 200,
              width: 100,
              height: 40,
              x: 100,
              y: 370,
            } as DOMRect;
          };

          const voiceButton = document.createElement('button');
          voiceButton.id = 'voiceSearchButton';
          voiceButton.getBoundingClientRect = () => {
            return {
              bottom: 410,
              top: 370,
              left: 150,
              right: 200,
              width: 50,
              height: 40,
              x: 150,
              y: 370,
            } as DOMRect;
          };
          document.body.appendChild(voiceButton);

          await microtasksFinished();
          actionMenu.showAt(anchor);
          await microtasksFinished();

          // Suggestions now load asynchronously.
          const repositionedPromise =
              eventToPromise('cr-action-menu-repositioned', actionMenu.$.menu);
          actionMenu.tabSuggestions = Array(10).fill({
            tabId: 1,
            title: 'Tab Item',
            url: {url: 'about:blank'},
            lastActiveTime: {internalValue: 0n},
            showInCurrentTabChip: false,
            showInPreviousTabChip: false,
            isLoading: false,
            recentTab: false,
            lastActive: {internalValue: 0n},
          });
          await Promise.all([microtasksFinished(), repositionedPromise]);

          const dialog = actionMenu.$.menu.getDialog();
          // The bottom of the dialog should be <= (higher than) the top of the
          // button (370px) to prevent overlap.
          const dialogBottom = dialog.getBoundingClientRect().bottom;
          assertTrue(dialogBottom <= 370);
          voiceButton.remove();
        });

    test(
        'Shows full menu for below, above, and right positions when space allows',
        async () => {
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 120,
            configurable: true,
          });

          // 1. Below position (spaceBelow = 800 - 500 = 300 >= 136)
          Object.defineProperty(
              window, 'innerHeight', {value: 800, configurable: true});
          anchor.getBoundingClientRect = () => {
            return {
              bottom: 500,
              top: 450,
              left: 100,
              right: 200,
              width: 100,
              height: 50,
              x: 100,
              y: 450,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();
          assertTrue(showAtCalls.length > 0);
          assertEquals(
              AnchorAlignment.AFTER_END,
              showAtCalls[showAtCalls.length - 1]!.anchorAlignmentY);
          assertEquals(
              '284px',
              actionMenu.$.menu.style.getPropertyValue(
                  '--contextual-menu-max-height'));

          // 2. Above position (spaceAbove = 200 >= 136, spaceBelow = 300 - 250
          // = 50 < 136)
          Object.defineProperty(
              window, 'innerHeight', {value: 300, configurable: true});
          anchor.getBoundingClientRect = () => {
            return {
              bottom: 250,
              top: 200,
              left: 100,
              right: 200,
              width: 100,
              height: 50,
              x: 100,
              y: 200,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();
          assertTrue(showAtCalls.length > 0);
          assertEquals(
              AnchorAlignment.BEFORE_START,
              showAtCalls[showAtCalls.length - 1]!.anchorAlignmentY);
          assertEquals(
              '184px',
              actionMenu.$.menu.style.getPropertyValue(
                  '--contextual-menu-max-height'));

          // 3. Right position (spaceAbove = 100 < 136, spaceBelow = 100 < 136,
          // right vertical = 250 - 32 >= 120)
          Object.defineProperty(
              window, 'innerHeight', {value: 250, configurable: true});
          anchor.getBoundingClientRect = () => {
            return {
              bottom: 150,
              top: 100,
              left: 100,
              right: 200,
              width: 100,
              height: 50,
              x: 100,
              y: 100,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();
          assertTrue(showAtCalls.length > 0);
          assertEquals(
              AnchorAlignment.AFTER_END,
              showAtCalls[showAtCalls.length - 1]!.anchorAlignmentX);
          assertEquals(
              AnchorAlignment.AFTER_START,
              showAtCalls[showAtCalls.length - 1]!.anchorAlignmentY);
          assertEquals(
              '',
              actionMenu.$.menu.style.getPropertyValue(
                  '--contextual-menu-max-height'));
        });

    test(
        'Reposition to right when suggestions load and it no longer fits vertically',
        async () => {
          // Mock window innerHeight and document clientHeight.
          Object.defineProperty(window, 'innerHeight', {
            value: 600,
            configurable: true,
          });
          Object.defineProperty(document.scrollingElement!, 'clientHeight', {
            value: 600,
            configurable: true,
          });

          // Empty suggestions initially.
          actionMenu.tabSuggestions = [];
          // Mock small scrollHeight for empty menu.
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 100,
            configurable: true,
          });

          actionMenu.inputState = new MockInputState({
            allowedInputTypes: [InputType.kBrowserTab],
          });

          // Anchor position: spaceBelow = 600 - 330 = 270. spaceAbove = 300.
          anchor.getBoundingClientRect = () => {
            return {
              bottom: 330,
              top: 300,
              left: 100,
              right: 130,
              width: 30,
              height: 30,
              x: 100,
              y: 300,
            } as DOMRect;
          };

          await microtasksFinished();
          // Act: Show the menu.
          actionMenu.showAt(anchor);
          await microtasksFinished();

          // Assert: It should be positioned below (since 100 + 16 < 270).
          assertEquals(2, showAtCalls.length);
          assertEquals(
              AnchorAlignment.AFTER_END, showAtCalls[1]!.anchorAlignmentY);
          assertEquals(
              AnchorAlignment.AFTER_START, showAtCalls[1]!.anchorAlignmentX);

          // Simulate suggestions loading.
          // Mock large scrollHeight and offsetHeight for populated menu.
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 400,
            configurable: true,
          });
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'offsetHeight', {
            value: 400,
            configurable: true,
          });

          // Set suggestions to trigger update.
          const tab = createTabSuggestion({tabId: 1, title: 'Tab 1'});
          actionMenu.tabSuggestions = [tab];
          await actionMenu.updateComplete;
          await microtasksFinished();

          // Assert: It should have called showAt again.
          assertEquals(4, showAtCalls.length);
          // It should now anchor right because 400 + 16 > 270 (below) and 400 +
          // 16 > 300 (above).
          assertEquals(
              AnchorAlignment.AFTER_END, showAtCalls[3]!.anchorAlignmentX);
          assertEquals(
              AnchorAlignment.AFTER_START, showAtCalls[3]!.anchorAlignmentY);

          // Verify actual position (shifted up to fit in viewport).
          const dialog = actionMenu.$.menu.getDialog();
          assertEquals('184px', dialog.style.top);

          // Restore mocks.
          Reflect.deleteProperty(document.scrollingElement!, 'clientHeight');
        });

    test('Positioning is correct when document is scrolled', async () => {
      const spacer = document.createElement('div');
      spacer.style.height = '2000px';
      document.body.appendChild(spacer);

      window.scrollTo(0, 100);
      assertEquals(100, window.scrollY);

      Object.defineProperty(window, 'innerHeight', {
        value: 600,
        configurable: true,
      });
      Object.defineProperty(document.scrollingElement!, 'clientHeight', {
        value: 600,
        configurable: true,
      });

      Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
        value: 100,
        configurable: true,
      });
      Object.defineProperty(actionMenu.$.menu.getDialog(), 'offsetHeight', {
        value: 100,
        configurable: true,
      });

      anchor.getBoundingClientRect = () => {
        return {
          bottom: 330,
          top: 300,
          left: 100,
          right: 200,
          width: 100,
          height: 30,
          x: 100,
          y: 300,
        } as DOMRect;
      };

      actionMenu.showAt(anchor);
      await microtasksFinished();

      const dialog = actionMenu.$.menu.getDialog();
      const dialogRect = dialog.getBoundingClientRect();

      window.scrollTo(0, 0);
      spacer.remove();
      Reflect.deleteProperty(document.scrollingElement!, 'clientHeight');

      assertEquals(330, dialogRect.top);
    });

    test(
        'Does not clamp to scrolled viewport top when repositioning during scroll',
        async () => {
          const spacer = document.createElement('div');
          spacer.style.height = '2000px';
          document.body.appendChild(spacer);

          window.scrollTo(0, 0);
          assertEquals(0, window.scrollY);

          Object.defineProperty(window, 'innerHeight', {
            value: 600,
            configurable: true,
          });
          Object.defineProperty(document.scrollingElement!, 'clientHeight', {
            value: 600,
            configurable: true,
          });

          Object.defineProperty(actionMenu.$.menu.getDialog(), 'scrollHeight', {
            value: 100,
            configurable: true,
          });
          Object.defineProperty(actionMenu.$.menu.getDialog(), 'offsetHeight', {
            value: 100,
            configurable: true,
          });

          let currentTop = 300;
          let currentBottom = 330;
          anchor.getBoundingClientRect = () => {
            return {
              bottom: currentBottom,
              top: currentTop,
              left: 100,
              right: 200,
              width: 100,
              height: 30,
              x: 100,
              y: currentTop,
            } as DOMRect;
          };

          actionMenu.showAt(anchor);
          await microtasksFinished();

          const dialog = actionMenu.$.menu.getDialog();
          assertEquals('330px', dialog.style.top);

          // Scroll document down by 350px so anchor moves up above viewport top
          // (-50px).
          window.scrollTo(0, 350);
          currentTop = -50;
          currentBottom = -20;

          // Trigger reapplyPosition_() (e.g. from layoutResizeObserver_ on
          // layout change).
          asInternal(actionMenu).reapplyPosition_();
          await microtasksFinished();

          // Verify dialog style.top in document coordinates remains 330px
          // (attached to anchor) instead of being clamped to scrollTop + 16px
          // (366px).
          assertEquals('330px', dialog.style.top);

          window.scrollTo(0, 0);
          spacer.remove();
          Reflect.deleteProperty(document.scrollingElement!, 'clientHeight');
        });
  });

  suite('ShareTabsFlyoutBehaviors', () => {
    setup(async () => {
      actionMenu.remove();
      actionMenu =
          document.createElement('cr-composebox-contextual-action-menu');
      actionMenu.contextManagementInComposeboxEnabled = true;
      actionMenu.tabSuggestions = [
        {
          tabId: 1,
          title: 'Tab 1',
          url: 'about:blank',
          lastActiveTime: {internalValue: 0n},
          showInCurrentTabChip: false,
          showInPreviousTabChip: false,
          isLoading: false,
          recentTab: false,
          lastActive: {internalValue: 0n},
        } as unknown as TabInfo,
      ];
      actionMenu.inputState = new MockInputState({
                                allowedInputTypes: [InputType.kBrowserTab],
                              }) as unknown as InputState;
      document.body.appendChild(actionMenu);
      await microtasksFinished();
    });

    test('shareTabFlyoutOpen changes based on events', async () => {
      actionMenu.showAt(actionMenu);
      await microtasksFinished();

      const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
      assertTrue(!!trigger);

      // row pointer enter sets true
      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();
      assertTrue(actionMenu.shareTabsFlyoutOpen);

      // arrow left sets false
      const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
      const firstTabItem =
          flyout.querySelector<HTMLElement>('button.dropdown-item');
      assertTrue(!!firstTabItem);
      firstTabItem.dispatchEvent(new KeyboardEvent(
          'keydown',
          {
            key: 'ArrowLeft',
            bubbles: true,
          },
          ));
      await microtasksFinished();
      assertFalse(actionMenu.shareTabsFlyoutOpen);

      // arrow right sets true
      trigger.dispatchEvent(
          new KeyboardEvent('keydown', {key: 'ArrowRight', bubbles: true}));
      await microtasksFinished();
      assertTrue(actionMenu.shareTabsFlyoutOpen);

      // resetShareTabsFlyout makes it false
      asInternal(actionMenu).resetShareTabsFlyout_();
      assertFalse(actionMenu.shareTabsFlyoutOpen);
    });

    test(
        'showAt calls updateFlyoutPosition if open, same with updated()',
        async () => {
          let updateFlyoutPositionCalled = false;
          asInternal(actionMenu).updateFlyoutPosition_ = () => {
            updateFlyoutPositionCalled = true;
          };

          actionMenu.shareTabsFlyoutOpen = true;
          actionMenu.showAt(actionMenu);
          assertTrue(updateFlyoutPositionCalled);

          updateFlyoutPositionCalled = false;
          // trigger updated
          actionMenu.tabSuggestions = [...actionMenu.tabSuggestions];
          await actionMenu.updateComplete;
          assertTrue(updateFlyoutPositionCalled);
        });

    test(
        'prefers reposition_ over showAt when tabSuggestions updates while flyout is open',
        async () => {
          let showAtCalled = false;
          let repositionCalled = false;

          actionMenu.showAt(actionMenu);
          await microtasksFinished();
          // Flush the initial ResizeObserver observation queued by
          // finalizeMenuOpen_() (delivered after the first frame's rAF
          // callbacks) before spying on reapplyPosition_().
          await new Promise(resolve => requestAnimationFrame(resolve));
          await new Promise(resolve => requestAnimationFrame(resolve));

          actionMenu.showAt = () => {
            showAtCalled = true;
          };
          asInternal(actionMenu).reapplyPosition_ = () => {
            repositionCalled = true;
          };

          actionMenu.shareTabsFlyoutOpen = false;
          actionMenu.tabSuggestions = [...actionMenu.tabSuggestions];
          await actionMenu.updateComplete;
          assertTrue(showAtCalled);
          assertFalse(repositionCalled);

          showAtCalled = false;
          repositionCalled = false;

          actionMenu.shareTabsFlyoutOpen = true;
          actionMenu.tabSuggestions = [...actionMenu.tabSuggestions];
          await actionMenu.updateComplete;
          assertFalse(showAtCalled);
          assertTrue(repositionCalled);
        });

    test(
        'pointerLeave is ignored for 1 second after 1st tab added',
        async () => {
          loadTimeData.overrideValues({
            keepMenuOpenOnTabSelectForRealbox: true,
          });
          actionMenu.showAt(actionMenu);
          await microtasksFinished();

          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();
          assertTrue(actionMenu.shareTabsFlyoutOpen);

          const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
          const tabButton =
              flyout.querySelector<HTMLElement>('button.dropdown-item')!;

          // Click tab to trigger 1 sec ignore
          tabButton.click();

          let scheduleCloseTimerCalled = false;
          asInternal(actionMenu).scheduleCloseTimer_ = () => {
            scheduleCloseTimerCalled = true;
          };

          // Pointer leave should be ignored
          trigger.dispatchEvent(new PointerEvent('pointerleave'));
          assertFalse(scheduleCloseTimerCalled);
        });

    test(
        'deleteTabContext, addTabContext close menu if ntp flag is off', () => {
          // Set to NTP source and flag off
          asInternal(actionMenu).metricsSource_ = 'NewTabPage';
          loadTimeData.overrideValues({
            keepMenuOpenOnTabSelectForRealbox: false,
          });

          actionMenu.showAt(actionMenu);
          assertTrue(actionMenu.$.menu.open);

          // test addTabContext
          asInternal(actionMenu).addTabContext_({
            tabId: 1,
            title: 'Test',
            url: 'about:blank',
          } as unknown as TabInfo);
          assertFalse(actionMenu.$.menu.open);

          actionMenu.showAt(actionMenu);
          assertTrue(actionMenu.$.menu.open);

          // test deleteTabContext
          asInternal(actionMenu).deleteTabContext_('0');
          assertFalse(actionMenu.$.menu.open);
        });
  });

  suite('ShareTabsFlyoutViewportPositioning', () => {
    let trigger: HTMLElement;
    let flyout: HTMLElement;

    const TRIGGER_WIDTH = 240;
    const TRIGGER_HEIGHT = 32;

    function createMockTriggerRect(left: number, top: number): DOMRect {
      return {
        left: left,
        right: left + TRIGGER_WIDTH,
        top: top,
        bottom: top + TRIGGER_HEIGHT,
        width: TRIGGER_WIDTH,
        height: TRIGGER_HEIGHT,
        x: left,
        y: top,
      } as DOMRect;
    }

    setup(async () => {
      actionMenu.remove();
      actionMenu =
          document.createElement('cr-composebox-contextual-action-menu');
      actionMenu.contextManagementInComposeboxEnabled = true;
      // Provide enough suggestions so the unconstrained content height is tall.
      actionMenu.tabSuggestions = Array(50).fill({
        tabId: 1,
        title: 'Tab',
        url: 'about:blank',
        lastActiveTime: {internalValue: 0n},
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        isLoading: false,
        recentTab: false,
        lastActive: {internalValue: 0n},
      });
      actionMenu.inputState = new MockInputState({
        allowedInputTypes: [InputType.kBrowserTab],
      });
      document.body.appendChild(actionMenu);
      await microtasksFinished();

      actionMenu.showAt(actionMenu);
      await microtasksFinished();

      trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
      flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
      assertTrue(!!trigger);
      assertTrue(!!flyout);
    });

    test(
        'Positions flyout on the right when viewport width allows',
        async () => {
          const triggerLeft = 100;
          const triggerTop = 200;
          const viewportWidth = 1000;
          const viewportHeight = 800;

          Object.defineProperty(
              window, 'innerWidth', {value: viewportWidth, configurable: true});
          Object.defineProperty(
              window, 'innerHeight',
              {value: viewportHeight, configurable: true});
          Object.defineProperty(
              flyout, 'offsetWidth',
              {value: DEFAULT_FLYOUT_WIDTH_PX, configurable: true});

          trigger.getBoundingClientRect = () =>
              createMockTriggerRect(triggerLeft, triggerTop);

          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const expectedMaxHeight = `${
              Math.max(
                  MIN_MENU_HEIGHT_PX,
                  Math.min(
                      SHARE_TABS_FLYOUT_MAX_HEIGHT_PX,
                      viewportHeight - triggerTop - VIEWPORT_BUFFER_PX))}px`;

          assertEquals('right', flyout.getAttribute('data-position'));
          assertEquals(expectedMaxHeight, flyout.style.maxHeight);
        });

    test(
        'Positions flyout to left when viewport is restricted on right',
        async () => {
          const triggerLeft = 350;
          const triggerTop = 150;
          const viewportWidth = 600;
          const viewportHeight = 700;

          Object.defineProperty(
              window, 'innerWidth', {value: viewportWidth, configurable: true});
          Object.defineProperty(
              window, 'innerHeight',
              {value: viewportHeight, configurable: true});
          Object.defineProperty(
              flyout, 'offsetWidth',
              {value: DEFAULT_FLYOUT_WIDTH_PX, configurable: true});

          trigger.getBoundingClientRect = () =>
              createMockTriggerRect(triggerLeft, triggerTop);

          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const expectedMaxHeight = `${
              Math.max(
                  MIN_MENU_HEIGHT_PX,
                  Math.min(
                      SHARE_TABS_FLYOUT_MAX_HEIGHT_PX,
                      viewportHeight - triggerTop - VIEWPORT_BUFFER_PX))}px`;

          assertEquals('left', flyout.getAttribute('data-position'));
          assertEquals(expectedMaxHeight, flyout.style.maxHeight);
        });

    test(
        'Positions flyout to bottom when there is not enough viewport width',
        async () => {
          const triggerLeft = 100;
          const triggerTop = 100;
          const viewportWidth = 500;
          const viewportHeight = 600;

          Object.defineProperty(
              window, 'innerWidth', {value: viewportWidth, configurable: true});
          Object.defineProperty(
              window, 'innerHeight',
              {value: viewportHeight, configurable: true});
          Object.defineProperty(
              flyout, 'offsetWidth',
              {value: DEFAULT_FLYOUT_WIDTH_PX, configurable: true});

          trigger.getBoundingClientRect = () =>
              createMockTriggerRect(triggerLeft, triggerTop);

          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const expectedMaxHeight = `${
              Math.max(
                  MIN_MENU_HEIGHT_PX,
                  Math.min(
                      SHARE_TABS_FLYOUT_MAX_HEIGHT_PX,
                      viewportHeight -
                          (triggerTop + TRIGGER_HEIGHT +
                           SHARE_TABS_FLYOUT_GAP_PX) -
                          VIEWPORT_BUFFER_PX))}px`;

          assertEquals('bottom', flyout.getAttribute('data-position'));
          assertEquals(expectedMaxHeight, flyout.style.maxHeight);
        });

    test('Share tabs flyout scrollbar styles', async () => {
      // Arrange: Ensure tab suggestions exist so the flyout can be triggered.
      const tabInfo = createTabSuggestion({
        tabId: 101,
        title: 'Scrollbar Test Tab 1',
        url: 'about:blank/1',
      });
      actionMenu.tabSuggestions = Array(15).fill(tabInfo);
      actionMenu.inputState = new MockInputState({
        allowedInputTypes: [InputType.kBrowserTab],
      });

      // Act: Show the action menu and trigger the share tabs flyout open.
      actionMenu.showAt(actionMenu);
      await microtasksFinished();

      const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
      assertTrue(!!trigger);
      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();

      // Assert: Verify flyout container is rendered and properly styled.
      const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
      assertTrue(!!flyout);
      assertFalse(flyout.hidden);

      // Verify computed overflow and width styles match expectations.
      const computedStyle = window.getComputedStyle(flyout);
      assertEquals('auto', computedStyle.overflowY);
      assertEquals('hidden', computedStyle.overflowX);
      assertEquals('320px', computedStyle.width);

      // Verify the flyout does not have inline scrollbar-width override.
      assertFalse(flyout.style.getPropertyValue('scrollbar-width') === 'thin');
    });

    test('Reposition retains share tabs flyout scroll position', async () => {
      const tabSuggestions: TabInfo[] = [];
      for (let i = 0; i < 15; i++) {
        tabSuggestions.push(createTabSuggestion({
          tabId: 100 + i,
          title: `Tab ${i}`,
          url: `about:blank/${i}`,
        }));
      }
      actionMenu.tabSuggestions = tabSuggestions;
      actionMenu.inputState = new MockInputState({
        allowedInputTypes: [InputType.kBrowserTab],
      });
      await microtasksFinished();

      actionMenu.showAt(actionMenu);
      await microtasksFinished();

      const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
      assertTrue(!!trigger);
      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();

      const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
      assertTrue(!!flyout);
      assertFalse(flyout.hidden);

      // Flush the initial open-flyout scroll-reset rAF before scrolling so it
      // cannot race with setting `scrollTop` below.
      await new Promise(resolve => requestAnimationFrame(resolve));

      flyout.scrollTop = 120;
      assertEquals(120, flyout.scrollTop);

      actionMenu.reposition();
      await microtasksFinished();
      await new Promise(resolve => requestAnimationFrame(resolve));
      assertEquals(120, flyout.scrollTop);

      actionMenu.close();
      await microtasksFinished();
    });

    test('Unbounded menu enabled property and flyout positioning', async () => {
      actionMenu.unboundedMenuEnabled = true;
      await microtasksFinished();
      assertTrue(actionMenu.hasAttribute('unbounded-menu-enabled'));

      const tabInfo = createTabSuggestion({
        tabId: 101,
        title: 'Unbounded Test Tab',
        url: 'about:blank/1',
      });
      actionMenu.tabSuggestions = [tabInfo];
      actionMenu.contextManagementInComposeboxEnabled = true;
      actionMenu.inputState = new MockInputState({
        allowedInputTypes: [InputType.kBrowserTab],
      });

      actionMenu.showAt(actionMenu);
      await microtasksFinished();

      const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
      assertTrue(isVisible(trigger));
      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();

      const flyout = $$(actionMenu, '.share-tabs-flyout') as HTMLElement;
      assertTrue(isVisible(flyout));
      assertTrue(!!flyout.getAttribute('data-position'));

      const wrapper = $$(actionMenu, '.menu-outer-wrapper') as HTMLElement;
      assertTrue(!!wrapper);
      assertEquals(
          flyout.getAttribute('data-position'),
          wrapper.getAttribute('data-flyout-position'));

      // Test resetting flyout scroll on close/reopen
      flyout.scrollTop = 50;
      trigger.dispatchEvent(new PointerEvent('pointerleave'));
      trigger.dispatchEvent(new PointerEvent('pointerenter'));
      await microtasksFinished();
      assertEquals(0, flyout.scrollTop);
    });

    test(
        'closes menu on tab click when unboundedMenuEnabled is true',
        async () => {
          const tabInfo = createTabSuggestion({
            tabId: 201,
            title: 'Unbounded Click Tab',
            url: 'about:blank/201',
          });
          actionMenu.tabSuggestions = [tabInfo];
          actionMenu.contextManagementInComposeboxEnabled = true;
          actionMenu.inputState = new MockInputState({
            allowedInputTypes: [InputType.kBrowserTab],
          });
          actionMenu.unboundedMenuEnabled = true;
          actionMenu.showAt(actionMenu);
          await microtasksFinished();
          assertTrue(actionMenu.$.menu.open);

          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          assertTrue(isVisible(trigger));
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const tabButton = actionMenu.shadowRoot.querySelector<HTMLElement>(
              '.share-tabs-flyout .dropdown-item')!;
          assertTrue(isVisible(tabButton));
          tabButton.click();
          await microtasksFinished();

          assertFalse(actionMenu.$.menu.open);
        });

    test(
        'calls setUnbounded and uses screen bounds when ' +
            'unboundedMenuEnabled is true',
        async () => {
          const hadShowUnbounded =
              'showUnboundedElement' in HTMLElement.prototype;
          if (!hadShowUnbounded) {
            Object.defineProperty(
                HTMLElement.prototype, 'showUnboundedElement', {
                  configurable: true,
                  value: () => Promise.resolve(),
                });
          }
          let setUnboundedCalled = false;
          const origSetUnbounded =
              actionMenu.$.menu.setUnbounded.bind(actionMenu.$.menu);
          actionMenu.$.menu.setUnbounded = async () => {
            setUnboundedCalled = true;
            return origSetUnbounded();
          };

          try {
            actionMenu.unboundedMenuEnabled = true;
            await microtasksFinished();
            assertTrue(setUnboundedCalled);

            actionMenu.showAt(actionMenu);
            await microtasksFinished();
            assertTrue(actionMenu.$.menu.open);
            assertEquals(
                'default',
                getComputedStyle(actionMenu.$.menu.getDialog()).cursor);
            assertTrue(!!actionMenu.$.menu.style.getPropertyValue(
                '--contextual-menu-max-height'));
          } finally {
            actionMenu.close();
            if (!hadShowUnbounded) {
              delete (
                  HTMLElement.prototype as unknown as
                  Record<string, unknown>)['showUnboundedElement'];
            }
          }
        });

    test(
        'reposition in unbounded mode repositions without re-finalizing',
        async () => {
          const hadShowUnbounded =
              'showUnboundedElement' in HTMLElement.prototype;
          if (!hadShowUnbounded) {
            Object.defineProperty(
                HTMLElement.prototype, 'showUnboundedElement', {
                  configurable: true,
                  value: () => Promise.resolve(),
                });
          }

          try {
            actionMenu.unboundedMenuEnabled = true;
            await microtasksFinished();

            actionMenu.showAt(actionMenu);
            await microtasksFinished();
            assertTrue(actionMenu.$.menu.open);
            // Flush the initial ResizeObserver observation queued by
            // finalizeMenuOpen_() (delivered after the first frame's rAF
            // callbacks) before spying on reapplyPosition_().
            await new Promise(resolve => requestAnimationFrame(resolve));
            await new Promise(resolve => requestAnimationFrame(resolve));

            let reapplyCount = 0;
            let finalizeCount = 0;
            const origReapply =
                asInternal(actionMenu).reapplyPosition_.bind(actionMenu);
            asInternal(actionMenu).reapplyPosition_ = () => {
              reapplyCount++;
              origReapply();
            };
            asInternal(actionMenu).finalizeMenuOpen_ = () => {
              finalizeCount++;
            };

            actionMenu.reposition();
            await microtasksFinished();
            assertEquals(1, reapplyCount);
            assertEquals(0, finalizeCount);
          } finally {
            actionMenu.close();
            if (!hadShowUnbounded) {
              delete (
                  HTMLElement.prototype as unknown as
                  Record<string, unknown>)['showUnboundedElement'];
            }
          }
        });

    test(
        'ensureUnboundedAndOpen_ ignores stale anchor when showAt is called again',
        async () => {
          actionMenu.close();
          await microtasksFinished();
          const anchor1 = document.createElement('button');
          const anchor2 = document.createElement('button');
          document.body.appendChild(anchor1);
          document.body.appendChild(anchor2);

          const menu = actionMenu.$.menu;
          const origSetUnbounded = menu.setUnbounded;
          const origShowAt = menu.showAt;
          const hadShowUnbounded =
              'showUnboundedElement' in HTMLElement.prototype;
          if (!hadShowUnbounded) {
            Object.defineProperty(
                HTMLElement.prototype, 'showUnboundedElement', {
                  configurable: true,
                  value: () => {},
                });
          }

          const resolvers: Array<(value: boolean) => void> = [];
          const shownAnchors: HTMLElement[] = [];
          menu.setUnbounded = () => {
            return new Promise<boolean>(resolve => {
              resolvers.push(resolve);
            });
          };
          menu.showAt = (target, config) => {
            shownAnchors.push(target);
            origShowAt.call(menu, target, config);
          };

          try {
            actionMenu.unboundedMenuEnabled = true;
            await microtasksFinished();
            // Clear the initial setUnbounded() call from updated().
            resolvers.shift()?.(true);
            await microtasksFinished();

            actionMenu.showAt(anchor1);
            actionMenu.showAt(anchor2);
            assertEquals(2, resolvers.length);

            // Resolving the first in-flight call must not open with anchor1.
            resolvers[0]!(true);
            await microtasksFinished();
            assertEquals(0, shownAnchors.length);

            // Resolving the latest call opens with anchor2.
            resolvers[1]!(true);
            await microtasksFinished();
            assertEquals(1, shownAnchors.length);
            assertEquals(anchor2, shownAnchors[0]);
          } finally {
            actionMenu.close();
            menu.setUnbounded = origSetUnbounded;
            menu.showAt = origShowAt;
            if (!hadShowUnbounded) {
              delete (
                  HTMLElement.prototype as unknown as
                  Record<string, unknown>)['showUnboundedElement'];
            }
            anchor1.remove();
            anchor2.remove();
          }
        });

    test(
        'close cancels pending unbounded open before setUnbounded resolves',
        async () => {
          const hadShowUnbounded =
              'showUnboundedElement' in HTMLElement.prototype;
          if (!hadShowUnbounded) {
            Object.defineProperty(
                HTMLElement.prototype, 'showUnboundedElement', {
                  configurable: true,
                  value: () => Promise.resolve(),
                });
          }
          const resolvers: Array<(value: boolean) => void> = [];
          const origSetUnbounded = actionMenu.$.menu.setUnbounded;
          actionMenu.$.menu.setUnbounded = () => {
            return new Promise<boolean>(resolve => {
              resolvers.push(resolve);
            });
          };

          try {
            actionMenu.unboundedMenuEnabled = true;
            await microtasksFinished();
            // Resolve the initial setUnbounded() call from updated().
            resolvers.shift()?.(true);
            await microtasksFinished();

            actionMenu.showAt(actionMenu);
            assertEquals(1, resolvers.length);
            actionMenu.close();
            resolvers[0]!(true);
            await microtasksFinished();

            assertFalse(actionMenu.$.menu.open);
          } finally {
            actionMenu.close();
            actionMenu.$.menu.setUnbounded = origSetUnbounded;
            if (!hadShowUnbounded) {
              delete (
                  HTMLElement.prototype as unknown as
                  Record<string, unknown>)['showUnboundedElement'];
            }
          }
        });
  });

  suite('SmartTabSharingMetrics', () => {
    let metrics: MetricsTracker;

    setup(() => {
      metrics = fakeMetricsPrivate();
    });

    test(
        'Logs OMNIBOX_COMPOSEBOX when shown directly from NewTabPage',
        async () => {
          asInternal(actionMenu).metricsSource_ = 'NewTabPage';
          actionMenu.smartTabSharingVisible = true;
          actionMenu.smartTabSharingActive = true;

          actionMenu.showAt(actionMenu);
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown'));
          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown',
                  SmartTabSharingSurface.OMNIBOX_COMPOSEBOX));
        });

    test(
        'Logs OMNIBOX_COMPOSEBOX when shown directly from Omnibox',
        async () => {
          asInternal(actionMenu).metricsSource_ = 'Omnibox';
          actionMenu.smartTabSharingVisible = true;
          actionMenu.smartTabSharingActive = true;

          actionMenu.showAt(actionMenu);
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown'));
          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown',
                  SmartTabSharingSurface.OMNIBOX_COMPOSEBOX));
        });

    test(
        'Logs CONTEXTUAL_SEARCHBOX when shown directly from ContextualTasks',
        async () => {
          asInternal(actionMenu).metricsSource_ = 'ContextualTasks';
          actionMenu.smartTabSharingVisible = true;
          actionMenu.smartTabSharingActive = true;

          actionMenu.showAt(actionMenu);
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown'));
          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown',
                  SmartTabSharingSurface.CONTEXTUAL_SEARCHBOX));
        });

    test(
        'Does not log when smartTabSharingActive is false and flyout is closed',
        async () => {
          asInternal(actionMenu).metricsSource_ = 'NewTabPage';
          actionMenu.smartTabSharingVisible = true;
          actionMenu.smartTabSharingActive = false;

          actionMenu.showAt(actionMenu);
          await microtasksFinished();

          assertEquals(
              0,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown'));
        });

    test(
        'Logs when smartTabSharingActive is false but flyout is open',
        async () => {
          asInternal(actionMenu).metricsSource_ = 'NewTabPage';
          actionMenu.smartTabSharingVisible = true;
          actionMenu.smartTabSharingActive = false;
          actionMenu.contextManagementInComposeboxEnabled = true;
          actionMenu.tabSuggestions = [createTabSuggestion()];
          actionMenu.inputState = new MockInputState({
            allowedInputTypes: [InputType.kBrowserTab],
          });

          actionMenu.showAt(actionMenu);
          await microtasksFinished();

          // Open flyout
          actionMenu.shareTabsFlyoutOpen = true;
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown'));
          assertEquals(
              1,
              metrics.count(
                  'ContextualSearch.SmartTabSharing.MenuOptionShown',
                  SmartTabSharingSurface.OMNIBOX_COMPOSEBOX));
        });

    test('Logs only once per show', async () => {
      asInternal(actionMenu).metricsSource_ = 'NewTabPage';
      actionMenu.smartTabSharingVisible = true;
      actionMenu.smartTabSharingActive = true;

      actionMenu.showAt(actionMenu);
      await microtasksFinished();

      assertEquals(
          1, metrics.count('ContextualSearch.SmartTabSharing.MenuOptionShown'));

      // Trigger update and reposition without closing, should not log again
      actionMenu.requestUpdate();
      await microtasksFinished();
      assertEquals(
          1, metrics.count('ContextualSearch.SmartTabSharing.MenuOptionShown'));

      actionMenu.reposition();
      await microtasksFinished();
      assertEquals(
          1, metrics.count('ContextualSearch.SmartTabSharing.MenuOptionShown'));

      // Refreshing tabSuggestions calls showAt() from updated(); should still
      // log only once per open.
      actionMenu.tabSuggestions = [createTabSuggestion({tabId: 1})];
      await microtasksFinished();
      assertEquals(
          1, metrics.count('ContextualSearch.SmartTabSharing.MenuOptionShown'));

      // Close and re-show, should log again
      const closePromise = eventToPromise('close', actionMenu);
      actionMenu.close();
      await closePromise;

      actionMenu.showAt(actionMenu);
      await microtasksFinished();
      assertEquals(
          2, metrics.count('ContextualSearch.SmartTabSharing.MenuOptionShown'));
    });
  });

  suite('Accessibility', () => {
    test(
        'ensure accessibility of wrappers, dividers, headers, and flyout',
        async () => {
          loadTimeData.overrideValues({
            ShowContextMenuHeaders: true,
          });

          actionMenu.remove();
          actionMenu =
              document.createElement('cr-composebox-contextual-action-menu');
          actionMenu.contextManagementInComposeboxEnabled = true;
          const tabs = [
            createTabSuggestion(
                {tabId: 1, title: 'Tab 1', url: 'about:blank/1'}),
            createTabSuggestion(
                {tabId: 2, title: 'Tab 2', url: 'about:blank/2'}),
          ];
          actionMenu.tabSuggestions = tabs;
          actionMenu.inputState = new MockInputState({
            allowedInputTypes: [
              InputType.kBrowserTab,
              InputType.kLensImage,
              InputType.kLensFile,
            ],
            allowedTools: [
              ToolMode.kImageGen,
              ToolMode.kDeepSearch,
              ToolMode.kCanvas,
            ],
            toolsSectionConfig: {header: 'Tools'},
            allowedModels: [ModelMode.kGeminiRegular],
            modelSectionConfig: {header: 'Models'},
          });
          document.body.appendChild(actionMenu);
          await microtasksFinished();

          actionMenu.showAt(actionMenu);
          await microtasksFinished();
          assertTrue(actionMenu.$.menu.open);

          // Verify wrappers have role="presentation".
          const outerWrapper =
              actionMenu.shadowRoot.querySelector('.menu-outer-wrapper');
          assertTrue(!!outerWrapper);
          assertEquals('presentation', outerWrapper.getAttribute('role'));

          const mainCard =
              actionMenu.shadowRoot.querySelector('.main-menu-card');
          assertTrue(!!mainCard);
          assertEquals('presentation', mainCard.getAttribute('role'));

          const shareTabsContainer =
              actionMenu.shadowRoot.querySelector('.share-tabs-container');
          assertTrue(!!shareTabsContainer);
          assertEquals('presentation', shareTabsContainer.getAttribute('role'));

          // Verify dividers have aria-hidden="true".
          const dividers =
              Array.from(actionMenu.shadowRoot.querySelectorAll('hr'));
          assertTrue(dividers.length > 0);
          for (const hr of dividers) {
            assertEquals('true', hr.getAttribute('aria-hidden'));
          }

          // Verify headers have aria-hidden="true".
          const toolHeader = actionMenu.shadowRoot.querySelector('#toolHeader');
          assertTrue(!!toolHeader);
          assertEquals('true', toolHeader.getAttribute('aria-hidden'));

          const modelHeader =
              actionMenu.shadowRoot.querySelector('#modelHeader');
          assertTrue(!!modelHeader);
          assertEquals('true', modelHeader.getAttribute('aria-hidden'));

          // Verify flyout is aria-hidden when closed.
          const flyout = actionMenu.shadowRoot.querySelector<HTMLElement>(
              '.share-tabs-flyout');
          assertTrue(!!flyout);
          assertEquals('true', flyout.getAttribute('aria-hidden'));

          // Open flyout by hovering over Share Tabs trigger.
          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          assertTrue(!!trigger);
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          // Verify flyout is not aria-hidden when open.
          assertEquals('false', flyout.getAttribute('aria-hidden'));
        });
  });

  suite('ContextualSearchTabPickerTelemetry', () => {
    const POSITION_METRIC_PREFIX =
        'ContextualSearch.TabPicker.SelectedTabPosition.';
    const IS_ACTIVE_METRIC_PREFIX =
        'ContextualSearch.TabPicker.SelectedTabIsActive.';
    let metrics: MetricsTracker;

    setup(async () => {
      metrics = fakeMetricsPrivate();
      asInternal(actionMenu).metricsSource_ = 'ContextualTasks';
      actionMenu.inputState = new MockInputState({
        allowedInputTypes: [
          InputType.kBrowserTab,
          InputType.kLensFile,
          InputType.kDrive,
        ],
        allowedTools: [
          ToolMode.kImageGen,
          ToolMode.kDeepSearch,
          ToolMode.kCanvas,
        ],
      });
      actionMenu.tabSuggestions = [
        createTabSuggestion({tabId: 1, title: 'Recent Tab'}),
        createTabSuggestion(
            {tabId: 2, title: 'Active Tab', showInCurrentTabChip: true}),
        createTabSuggestion({tabId: 3, title: 'BG Tab'}),
      ];
      actionMenu.recentTabId = 1;
      actionMenu.contextManagementInComposeboxEnabled = true;
      actionMenu.showAt(actionMenu);
      await microtasksFinished();
    });

    test(
        'Records ContextualSearch.TabPicker.SelectedTab{IsActive,Position}.ContextualTasksWebUi when tab is selected',
        async () => {
          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          assertTrue(!!trigger);
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const flyout = actionMenu.shadowRoot.querySelector<HTMLElement>(
              '.share-tabs-flyout');
          assertTrue(!!flyout);
          const tabItems = Array.from(
              flyout.querySelectorAll<HTMLButtonElement>('.dropdown-item'));
          assertEquals(3, tabItems.length);

          // Only tab 1 is the active tab, so the two axes disagree and the
          // assertions below would fail if they were conflated.
          const expectations = [
            {position: 0, isActive: false},
            {position: 1, isActive: true},
            {position: 2, isActive: false},
          ];
          for (const expected of expectations) {
            metrics = fakeMetricsPrivate();
            tabItems[expected.position]!.click();
            await microtasksFinished();

            assertEquals(
                1,
                metrics.count(
                    `${POSITION_METRIC_PREFIX}ContextualTasksWebUi`,
                    expected.position));
            assertEquals(
                1,
                metrics.count(
                    `${IS_ACTIVE_METRIC_PREFIX}ContextualTasksWebUi`,
                    expected.isActive));
          }
        });

    test(
        'Records ContextualSearch.TabPicker metrics for NewTabPage and Omnibox surfaces',
        async () => {
          const testCases = [
            {source: 'NewTabPage', suffix: 'NewTabPage'},
            {source: 'Omnibox', suffix: 'Omnibox'},
            {source: 'OmniboxEverywhere', suffix: 'Omnibox'},
          ];

          for (const tc of testCases) {
            asInternal(actionMenu).metricsSource_ = tc.source;
            await microtasksFinished();

            const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
            assertTrue(!!trigger);
            trigger.dispatchEvent(new PointerEvent('pointerenter'));
            await microtasksFinished();

            const flyout = actionMenu.shadowRoot.querySelector<HTMLElement>(
                '.share-tabs-flyout');
            assertTrue(!!flyout);
            const tabItems = Array.from(
                flyout.querySelectorAll<HTMLButtonElement>('.dropdown-item'));
            assertTrue(tabItems.length > 0);

            metrics = fakeMetricsPrivate();
            tabItems[0]!.click();
            await microtasksFinished();

            assertEquals(
                1, metrics.count(`${POSITION_METRIC_PREFIX}${tc.suffix}`, 0));
            assertEquals(
                1,
                metrics.count(`${IS_ACTIVE_METRIC_PREFIX}${tc.suffix}`, false));
          }
        });

    test(
        'Does not record ContextualSearch.TabPicker metrics when metricsSource is unrecognized',
        async () => {
          asInternal(actionMenu).metricsSource_ = 'UnknownSource';
          await microtasksFinished();

          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          assertTrue(!!trigger);
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const flyout = actionMenu.shadowRoot.querySelector<HTMLElement>(
              '.share-tabs-flyout');
          assertTrue(!!flyout);
          const tabItems = Array.from(
              flyout.querySelectorAll<HTMLButtonElement>('.dropdown-item'));
          assertTrue(tabItems.length > 0);

          metrics = fakeMetricsPrivate();
          tabItems[0]!.click();
          await microtasksFinished();

          for (const surface
                   of [...Object.values(TabPickerSurface), 'UnknownSource']) {
            assertEquals(
                0, metrics.count(`${POSITION_METRIC_PREFIX}${surface}`));
            assertEquals(
                0, metrics.count(`${IS_ACTIVE_METRIC_PREFIX}${surface}`));
          }
        });

    test(
        'Omits ContextualSearch.TabPicker.SelectedTabIsActive when no active tab candidate exists',
        async () => {
          actionMenu.tabSuggestions = [
            createTabSuggestion({tabId: 1, title: 'Tab 1'}),
            createTabSuggestion({tabId: 2, title: 'Tab 2'}),
          ];
          await microtasksFinished();

          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          assertTrue(!!trigger);
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const flyout = actionMenu.shadowRoot.querySelector<HTMLElement>(
              '.share-tabs-flyout');
          assertTrue(!!flyout);
          const tabItems = Array.from(
              flyout.querySelectorAll<HTMLButtonElement>('.dropdown-item'));
          assertTrue(tabItems.length > 0);

          metrics = fakeMetricsPrivate();
          tabItems[0]!.click();
          await microtasksFinished();

          assertEquals(
              1,
              metrics.count(
                  `${POSITION_METRIC_PREFIX}ContextualTasksWebUi`, 0));
          assertEquals(
              0,
              metrics.count(`${IS_ACTIVE_METRIC_PREFIX}ContextualTasksWebUi`));
        });
  });

  test(
      'unbounded reposition_ skips positionDialog_ and updateFlyoutPosition_ ' +
          'respects secondary monitor bounds',
      async () => {
        const hadShowUnbounded =
            'showUnboundedElement' in HTMLElement.prototype;
        if (!hadShowUnbounded) {
          Object.defineProperty(HTMLElement.prototype, 'showUnboundedElement', {
            configurable: true,
            value: () => Promise.resolve(),
          });
        }
        const hadHideUnbounded =
            'hideUnboundedElement' in HTMLElement.prototype;
        if (!hadHideUnbounded) {
          Object.defineProperty(HTMLElement.prototype, 'hideUnboundedElement', {
            configurable: true,
            value: () => Promise.resolve(),
          });
        }

        actionMenu.unboundedMenuEnabled = true;
        actionMenu.contextManagementInComposeboxEnabled = true;
        actionMenu.inputState = new MockInputState({
          allowedInputTypes: [InputType.kBrowserTab],
        });
        actionMenu.tabSuggestions = [createTabSuggestion({tabId: 1})];
        const anchor = document.createElement('button');
        anchor.style.position = 'fixed';
        anchor.style.top = '40px';
        anchor.style.left = '40px';
        anchor.style.width = '24px';
        anchor.style.height = '24px';
        document.body.appendChild(anchor);

        const origScrollingElement =
            Object.getOwnPropertyDescriptor(document, 'scrollingElement');
        const origScreen = window.screen;
        const origScreenX = Object.getOwnPropertyDescriptor(window, 'screenX');
        const origScreenY = Object.getOwnPropertyDescriptor(window, 'screenY');

        try {
          await actionMenu.showAt(anchor);
          await microtasksFinished();

          Object.defineProperty(document, 'scrollingElement', {
            configurable: true,
            value: {scrollLeft: 150, scrollTop: 300},
          });
          let positionDialogCalled = false;
          const menuInternal = (actionMenu.$.menu as unknown) as {
            positionDialog_: (c: {top?: number, left?: number}) => void,
          };
          const origPositionDialog =
              menuInternal.positionDialog_.bind(actionMenu.$.menu);
          menuInternal.positionDialog_ = (c) => {
            positionDialogCalled = true;
            origPositionDialog(c);
          };

          asInternal(actionMenu).reapplyPosition_();
          assertFalse(positionDialogCalled);
          const dialog = actionMenu.$.menu.getDialog();
          assertEquals('', dialog.style.left);
          assertEquals('', dialog.style.top);
          assertEquals('', dialog.style.right);

          Object.defineProperty(window, 'screen', {
            configurable: true,
            value: {
              availLeft: 1920,
              availTop: 100,
              availWidth: 1280,
              availHeight: 720,
            },
          });
          Object.defineProperty(window, 'screenX', {
            configurable: true,
            value: 3050,
          });
          Object.defineProperty(window, 'screenY', {
            configurable: true,
            value: 150,
          });

          const trigger = $$(actionMenu, '#shareTabsTrigger') as HTMLElement;
          assertTrue(!!trigger);
          trigger.dispatchEvent(new PointerEvent('pointerenter'));
          await microtasksFinished();

          const flyout = actionMenu.shadowRoot.querySelector<HTMLElement>(
              '.share-tabs-flyout');
          assertTrue(!!flyout);
          assertEquals('left', flyout.getAttribute('data-position'));

          // When neither right nor left fits on the secondary monitor, the
          // flyout falls back to 'bottom' and clamps within secondary bounds.
          Object.defineProperty(window, 'screen', {
            configurable: true,
            value: {
              availLeft: 1920,
              availTop: 100,
              availWidth: 100,
              availHeight: 720,
            },
          });
          Object.defineProperty(window, 'screenX', {
            configurable: true,
            value: 1800,
          });
          asInternal(actionMenu).updateFlyoutPosition_();
          await microtasksFinished();
          assertEquals('bottom', flyout.getAttribute('data-position'));
          assertEquals(
              '0px',
              flyout.style.getPropertyValue('--share-tabs-flyout-indent'));
        } finally {
          actionMenu.close();
          anchor.remove();
          if (!hadShowUnbounded) {
            Reflect.deleteProperty(
                HTMLElement.prototype, 'showUnboundedElement');
          }
          if (!hadHideUnbounded) {
            Reflect.deleteProperty(
                HTMLElement.prototype, 'hideUnboundedElement');
          }
          if (origScrollingElement) {
            Object.defineProperty(
                document, 'scrollingElement', origScrollingElement);
          } else {
            delete (
                document as unknown as
                Record<string, unknown>)['scrollingElement'];
          }
          Object.defineProperty(window, 'screen', {
            configurable: true,
            value: origScreen,
          });
          if (origScreenX) {
            Object.defineProperty(window, 'screenX', origScreenX);
          } else {
            delete (window as unknown as Record<string, unknown>)['screenX'];
          }
          if (origScreenY) {
            Object.defineProperty(window, 'screenY', origScreenY);
          } else {
            delete (window as unknown as Record<string, unknown>)['screenY'];
          }
        }
      });
});
