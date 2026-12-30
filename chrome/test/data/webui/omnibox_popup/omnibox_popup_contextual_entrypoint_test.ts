// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://omnibox-popup.top-chrome/omnibox_popup.js';

import type {OmniboxPopupContextualEntrypointElement, OmniboxPopupPageRemote} from 'chrome://omnibox-popup.top-chrome/omnibox_popup.js';
import {omniboxPopupBrowserProxyFactory, OmniboxPopupPageHandlerRemote, SearchboxBrowserProxy} from 'chrome://omnibox-popup.top-chrome/omnibox_popup.js';
import {TabSuggestionsState} from 'chrome://resources/cr_components/composebox/common.js';
import type {ContextualEntrypointAndMenuElement} from 'chrome://resources/cr_components/composebox/contextual_entrypoint_and_menu.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {TabAttachmentSource} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {TabInfo} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import {InputType, ModelMode, ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import type {InputState} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {$$, eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {createDefaultInputState, TestSearchboxBrowserProxy} from './test_searchbox_browser_proxy.js';

suite('OmniboxPopupContextualEntrypointTest', () => {
  let element: OmniboxPopupContextualEntrypointElement;
  let testProxy: TestSearchboxBrowserProxy;
  let popupHandler: TestMock<OmniboxPopupPageHandlerRemote>&
      OmniboxPopupPageHandlerRemote;
  let popupCallbackRouter: OmniboxPopupPageRemote;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxAimPopupEnabled: true,
      searchboxLayoutMode: 'TallBottomContext',
      composeboxShowContextMenuDescription: false,
      composeboxShowCurrentTabChip: true,
      composeboxShowChip: true,
      composeboxShowLensIcon: true,
      // Read when the element is created.
      webuiContextMenuEnabled: false,
    });

    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);

    popupHandler = TestMock.fromClass(OmniboxPopupPageHandlerRemote);
    const {instance, remote} =
        omniboxPopupBrowserProxyFactory.createForTest(popupHandler);
    popupCallbackRouter = remote;
    omniboxPopupBrowserProxyFactory.setInstance(instance);

    element = document.createElement('omnibox-popup-contextual-entrypoint');
    element.inputState = {
      ...createDefaultInputState(),
      allowedInputTypes: [InputType.kBrowserTab],
    };
    element.isContentSharingEnabled = true;
    document.body.appendChild(element);
    testProxy.initVisibilityPrefs();
    await microtasksFinished();
  });

  test('LensSearchClickTriggersMojo', async () => {
    element.isLensSearchEligible = true;
    await microtasksFinished();

    const lensChip = $$<HTMLElement>(element, '#lensSearchChip');
    assertTrue(!!lensChip);

    lensChip.dispatchEvent(new CustomEvent('lens-search-click', {
      bubbles: true,
      composed: true,
    }));

    await testProxy.handler.whenCalled('openLensSearch');
    assertEquals(1, testProxy.handler.getCallCount('openLensSearch'));
  });

  test('AddTabContextTriggersMojo', async () => {
    element.isLensSearchEligible = true;
    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
      tabs: [{
        tabId: 123,
        title: 'Test Tab',
        url: 'https://example.com',
        showInCurrentTabChip: true,
      }],
    });

    popupCallbackRouter.onShow();
    await testProxy.handler.whenCalled('getRecentTabs');
    await microtasksFinished();

    const currentTabChip = $$<HTMLElement>(element, '#currentTabChip');
    assertTrue(!!currentTabChip);

    currentTabChip.dispatchEvent(new CustomEvent('add-tab-context', {
      detail: {id: 123, title: 'Test Tab', url: {url: 'https://example.com'}},
      bubbles: true,
      composed: true,
    }));

    assertEquals(1, testProxy.handler.getCallCount('addTabContext'));
    const [tabId, delayUpload] =
        await testProxy.handler.whenCalled('addTabContext');
    assertEquals(123, tabId);
    assertFalse(delayUpload);
  });

  test('OnShowRefreshesCurrentTab', async () => {
    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
      tabs: [{
        tabId: 456,
        title: 'Tab 456',
        url: 'https://google.com',
        showInCurrentTabChip: true,
      }],
    });

    popupCallbackRouter.onShow();
    await testProxy.handler.whenCalled('getRecentTabs');

    assertEquals(1, testProxy.handler.getCallCount('getRecentTabs'));
  });

  test('UsesNativeMenuWhenFeatureDisabledEvenWithWebUIShadow', async () => {
    element.webuiShadowEnabled = true;
    await microtasksFinished();

    assertTrue(
        isVisible($$(element, 'omnibox-popup-contextual-entrypoint-button')));
    assertFalse(
        isVisible($$(element, 'cr-composebox-contextual-entrypoint-and-menu')));
  });

  test('CompactModeHidesEntrypointButton', async () => {
    loadTimeData.overrideValues({
      searchboxLayoutMode: 'Compact',
    });

    const newElement =
        document.createElement('omnibox-popup-contextual-entrypoint');
    newElement.inputState = {
      ...createDefaultInputState(),
      allowedInputTypes: [InputType.kLensImage],
    };
    document.body.appendChild(newElement);
    testProxy.initVisibilityPrefs();
    await microtasksFinished();

    const entrypointButton = newElement.getContextEntrypointElement();
    assertFalse(!!entrypointButton);
  });

  test('CurrentTabChipHasPriorityOverLensChip', async () => {
    element.isLensSearchEligible = true;
    element.isLensIconEligible = true;
    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
      tabs: [{
        tabId: 123,
        title: 'Test Tab',
        url: 'https://example.com',
        showInCurrentTabChip: true,
      }],
    });

    popupCallbackRouter.onShow();
    await testProxy.handler.whenCalled('getRecentTabs');
    await microtasksFinished();

    const currentTabChip = $$<HTMLElement>(element, '#currentTabChip');
    assertTrue(!!currentTabChip);

    const lensChip = $$<HTMLElement>(element, '#lensSearchChip');
    assertFalse(!!lensChip);

    const lensIcon = $$<HTMLElement>(element, '#lensSearchIcon');
    assertTrue(!!lensIcon);
  });

  test('CurrentTabChipSuppressedWhenFeatureIneligible', async () => {
    loadTimeData.overrideValues({
      composeboxShowCurrentTabChip: false,
    });

    const newElement =
        document.createElement('omnibox-popup-contextual-entrypoint');
    newElement.inputState = {
      ...createDefaultInputState(),
      allowedInputTypes: [InputType.kBrowserTab],
    };
    newElement.isContentSharingEnabled = true;
    newElement.isLensSearchEligible = true;
    newElement.isLensIconEligible = true;
    document.body.appendChild(newElement);
    testProxy.initVisibilityPrefs();

    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
      tabs: [{
        tabId: 123,
        title: 'Test Tab',
        url: 'https://example.com',
        showInCurrentTabChip: true,
      }],
    });

    popupCallbackRouter.onShow();
    await testProxy.handler.whenCalled('getRecentTabs');
    await microtasksFinished();

    const currentTabChip = $$<HTMLElement>(newElement, '#currentTabChip');
    assertFalse(!!currentTabChip);

    const lensChip = $$<HTMLElement>(newElement, '#lensSearchChip');
    assertTrue(!!lensChip);

    const lensIcon = $$<HTMLElement>(newElement, '#lensSearchIcon');
    assertFalse(!!lensIcon);
  });

  test('BackgroundAndShapeProperties', async () => {
    const button = $$<HTMLElement&{applyContextButtonBackground?: boolean}>(
        element, '#context');
    assertTrue(!!button);
    const innerButton =
        button.shadowRoot?.querySelector<HTMLElement&{isOblongShape?: boolean}>(
            'cr-composebox-contextual-entrypoint-button');
    assertTrue(!!innerButton);
    assertTrue(button.applyContextButtonBackground ?? false);
    assertTrue(innerButton.isOblongShape ?? false);

    element.isLensSearchEligible = true;
    await microtasksFinished();
    assertFalse(button.applyContextButtonBackground ?? true);
    assertTrue(innerButton.isOblongShape ?? false);
  });

  test('PecApiInputTypeFiltering', async () => {
    const newElement =
        document.createElement('omnibox-popup-contextual-entrypoint');
    document.body.appendChild(newElement);
    testProxy.initVisibilityPrefs();
    newElement.isContentSharingEnabled = true;
    newElement.isLensSearchEligible = true;

    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
      tabs: [{
        tabId: 123,
        title: 'Test Tab',
        url: 'https://example.com',
        showInCurrentTabChip: true,
      }],
    });

    popupCallbackRouter.onShow();
    await testProxy.handler.whenCalled('getRecentTabs');

    // Without kBrowserTab allowed input type, tab chip should be hidden.
    newElement.inputState = {
      ...createDefaultInputState(),
      allowedInputTypes: [],
    };
    await microtasksFinished();

    let currentTabChip = $$<HTMLElement>(newElement, '#currentTabChip');
    assertFalse(!!currentTabChip);

    // With kBrowserTab allowed input type, tab chip should be shown.
    newElement.inputState = {
      ...createDefaultInputState(),
      allowedInputTypes: [InputType.kBrowserTab],
    };
    await microtasksFinished();

    currentTabChip = $$<HTMLElement>(newElement, '#currentTabChip');
    assertTrue(!!currentTabChip);
  });

  test('UpdateAimPopupEligibility', async () => {
    testProxy.page.updateAimPopupEligibility(true);
    await microtasksFinished();

    let entrypointButton = element.getContextEntrypointElement();
    assertTrue(!!entrypointButton);
    assertTrue(isVisible(entrypointButton));

    testProxy.page.updateAimPopupEligibility(false);
    await microtasksFinished();

    entrypointButton = element.getContextEntrypointElement();
    assertFalse(!!entrypointButton);
  });

  test('GetInputStateDoesNotOverwriteExistingPushState', async () => {
    let resolveGetInputState: (value: {state: InputState}) => void;
    testProxy.handler.setResultFor('getInputState', new Promise(resolve => {
                                     resolveGetInputState = resolve;
                                   }));
    const newElement =
        document.createElement('omnibox-popup-contextual-entrypoint');
    newElement.inputState = {
      ...createDefaultInputState(),
      allowedInputTypes: [InputType.kLensImage],
    };
    document.body.appendChild(newElement);
    testProxy.initVisibilityPrefs();

    // Simulate push update arriving before getInputState resolves.
    const pushedState: InputState = {
      ...createDefaultInputState(),
      allowedTools: [ToolMode.kDeepSearch],
    };
    testProxy.page.onInputStateChanged(pushedState);
    await microtasksFinished();

    assertEquals(1, newElement.inputState?.allowedTools.length);
    assertEquals(ToolMode.kDeepSearch, newElement.inputState?.allowedTools[0]);

    // Now resolve getInputState with empty state.
    resolveGetInputState!({state: createDefaultInputState()});
    await microtasksFinished();

    // Verify inputState was not overwritten with empty allowedTools.
    assertEquals(1, newElement.inputState?.allowedTools.length);
    assertEquals(ToolMode.kDeepSearch, newElement.inputState?.allowedTools[0]);
  });

  test('GetInputStateIgnoredAfterDisconnect', async () => {
    let resolveGetInputState: (value: {state: InputState}) => void;
    testProxy.handler.resetResolver('getInputState');
    testProxy.handler.setResultFor('getInputState', new Promise(resolve => {
                                     resolveGetInputState = resolve;
                                   }));
    const newElement =
        document.createElement('omnibox-popup-contextual-entrypoint');
    newElement.inputState = null;
    document.body.appendChild(newElement);
    await testProxy.handler.whenCalled('getInputState');

    newElement.remove();
    resolveGetInputState!({
      state: {
        ...createDefaultInputState(),
        allowedTools: [ToolMode.kDeepSearch],
      },
    });
    await microtasksFinished();

    assertEquals(null, newElement.inputState);
  });

  test('StaleGetInputStateIgnoredAfterReconnect', async () => {
    let resolveFirstGetInputState: (value: {state: InputState}) => void;
    let resolveSecondGetInputState: (value: {state: InputState}) => void;
    testProxy.handler.resetResolver('getInputState');
    testProxy.handler.setResultFor('getInputState', new Promise(resolve => {
                                     resolveFirstGetInputState = resolve;
                                   }));
    const newElement =
        document.createElement('omnibox-popup-contextual-entrypoint');
    newElement.inputState = null;
    document.body.appendChild(newElement);
    await testProxy.handler.whenCalled('getInputState');

    // Disconnect while the first pull is pending, then reconnect.
    newElement.remove();
    testProxy.handler.resetResolver('getInputState');
    testProxy.handler.setResultFor('getInputState', new Promise(resolve => {
                                     resolveSecondGetInputState = resolve;
                                   }));
    document.body.appendChild(newElement);
    await testProxy.handler.whenCalled('getInputState');

    // Resolving the stale pull from the prior connection must not populate
    // inputState or block the current connection's pull.
    resolveFirstGetInputState!({
      state: {
        ...createDefaultInputState(),
        allowedTools: [ToolMode.kImageGen],
      },
    });
    await microtasksFinished();
    assertEquals(null, newElement.inputState);

    resolveSecondGetInputState!({
      state: {
        ...createDefaultInputState(),
        allowedTools: [ToolMode.kDeepSearch],
      },
    });
    await microtasksFinished();
    const updatedState = newElement.inputState as InputState | null;
    assertTrue(!!updatedState);
    assertEquals(1, updatedState.allowedTools.length);
    assertEquals(ToolMode.kDeepSearch, updatedState.allowedTools[0]);
  });

  test('ReconnectRefetchesInputStateAfterPopulatedDisconnect', async () => {
    testProxy.handler.resetResolver('getInputState');
    testProxy.handler.setPromiseResolveFor<'getInputState'>('getInputState', {
      state: {
        ...createDefaultInputState(),
        allowedTools: [ToolMode.kImageGen],
      },
    });
    const newElement =
        document.createElement('omnibox-popup-contextual-entrypoint');
    newElement.inputState = null;
    document.body.appendChild(newElement);
    await testProxy.handler.whenCalled('getInputState');
    await microtasksFinished();
    const initialState = newElement.inputState as InputState | null;
    assertTrue(!!initialState);
    assertEquals(ToolMode.kImageGen, initialState.allowedTools[0]);

    newElement.remove();
    assertEquals(null, newElement.inputState);

    testProxy.handler.resetResolver('getInputState');
    testProxy.handler.setPromiseResolveFor<'getInputState'>('getInputState', {
      state: {
        ...createDefaultInputState(),
        allowedTools: [ToolMode.kDeepSearch],
      },
    });
    document.body.appendChild(newElement);
    await testProxy.handler.whenCalled('getInputState');
    await microtasksFinished();

    const updatedState = newElement.inputState as InputState | null;
    assertTrue(!!updatedState);
    assertEquals(1, updatedState.allowedTools.length);
    assertEquals(ToolMode.kDeepSearch, updatedState.allowedTools[0]);
  });

  // Name of the native element identifier that anchors the AskG Lens icon IPH.
  const LENS_ICON_IPH_ANCHOR_ID = 'kOmniboxPopupLensIconElementId';

  // Creates an element showing the Lens icon, with the Lens icon IPH param set
  // to `iphEnabled`.
  async function createElementWithLensIcon(iphEnabled: boolean):
      Promise<OmniboxPopupContextualEntrypointElement> {
    loadTimeData.overrideValues({askGLensIconIphEnabled: iphEnabled});
    const newElement =
        document.createElement('omnibox-popup-contextual-entrypoint');
    newElement.inputState = {
      ...createDefaultInputState(),
      allowedInputTypes: [InputType.kBrowserTab],
    };
    newElement.isContentSharingEnabled = true;
    newElement.isLensIconEligible = true;
    document.body.appendChild(newElement);
    testProxy.initVisibilityPrefs();
    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>(
        'getRecentTabs', {tabs: []});
    popupCallbackRouter.onShow();
    await microtasksFinished();
    return newElement;
  }

  // Returns the icon button inside the Lens icon, which anchors the IPH.
  function getLensIconButton(parent: HTMLElement): HTMLElement|null {
    const lensIcon = $$<HTMLElement>(parent, '#lensSearchIcon');
    return lensIcon?.shadowRoot?.querySelector<HTMLElement>('#lensIcon') ??
        null;
  }

  test('LensIconIphAnchorsToLensIconButton', async () => {
    const newElement = await createElementWithLensIcon(/*iphEnabled=*/ true);

    const lensIcon = $$<HTMLElement>(newElement, '#lensSearchIcon');
    assertTrue(!!lensIcon);
    const lensIconButton = getLensIconButton(newElement);
    assertTrue(!!lensIconButton);

    // The anchor is the icon button, not the host, whose bounds include a
    // leading margin.
    assertEquals(LENS_ICON_IPH_ANCHOR_ID, lensIconButton.dataset['nativeId']);
    assertEquals(undefined, lensIcon.dataset['nativeId']);
  });

  test('LensIconIphAnchorUnregisteredWhenLensIconHidden', async () => {
    const newElement = await createElementWithLensIcon(/*iphEnabled=*/ true);
    const lensIconButton = getLensIconButton(newElement);
    assertTrue(!!lensIconButton);
    assertEquals(LENS_ICON_IPH_ANCHOR_ID, lensIconButton.dataset['nativeId']);

    newElement.isLensIconEligible = false;
    await microtasksFinished();

    assertFalse(!!$$<HTMLElement>(newElement, '#lensSearchIcon'));
    assertEquals(undefined, lensIconButton.dataset['nativeId']);
  });

  test('LensIconIphAnchorUnregisteredWhenPageHidden', async () => {
    const newElement = await createElementWithLensIcon(/*iphEnabled=*/ true);
    const lensIconButton = getLensIconButton(newElement);
    assertTrue(!!lensIconButton);
    assertEquals(LENS_ICON_IPH_ANCHOR_ID, lensIconButton.dataset['nativeId']);

    // The popup's page is hidden, not destroyed, when the popup closes.
    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();
    assertEquals(undefined, lensIconButton.dataset['nativeId']);

    // Restore the real `document.visibilityState` (visible).
    delete (document as {visibilityState?: string}).visibilityState;
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();
    assertEquals(LENS_ICON_IPH_ANCHOR_ID, lensIconButton.dataset['nativeId']);
  });

  test('LensIconIphAnchorNotRegisteredWhenParamDisabled', async () => {
    const newElement = await createElementWithLensIcon(/*iphEnabled=*/ false);
    const lensIconButton = getLensIconButton(newElement);
    assertTrue(!!lensIconButton);
    assertEquals(undefined, lensIconButton.dataset['nativeId']);
  });
});

// `kWebUIOmniboxPopupWebUIContextMenu`.
suite('OmniboxPopupContextualEntrypointWebUIMenuTest', () => {
  let element: OmniboxPopupContextualEntrypointElement;
  let testProxy: TestSearchboxBrowserProxy;
  let popupHandler: TestMock<OmniboxPopupPageHandlerRemote>&
      OmniboxPopupPageHandlerRemote;
  let popupCallbackRouter: OmniboxPopupPageRemote;

  function getMenu(): ContextualEntrypointAndMenuElement {
    const menu = $$<ContextualEntrypointAndMenuElement>(
        element, 'cr-composebox-contextual-entrypoint-and-menu');
    assertTrue(!!menu);
    return menu;
  }

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      omniboxAimPopupEnabled: true,
      searchboxLayoutMode: 'TallBottomContext',
      composeboxShowContextMenuDescription: false,
      composeboxShowCurrentTabChip: false,
      composeboxShowChip: false,
      composeboxShowLensIcon: false,
      webuiContextMenuEnabled: true,
    });

    testProxy = new TestSearchboxBrowserProxy();
    SearchboxBrowserProxy.setInstance(testProxy);
    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>(
        'getRecentTabs', {tabs: []});

    popupHandler = TestMock.fromClass(OmniboxPopupPageHandlerRemote);
    const {instance, remote} =
        omniboxPopupBrowserProxyFactory.createForTest(popupHandler);
    popupCallbackRouter = remote;
    omniboxPopupBrowserProxyFactory.setInstance(instance);

    const initialInputState = {
      ...createDefaultInputState(),
      allowedInputTypes:
          [InputType.kBrowserTab, InputType.kLensImage, InputType.kLensFile],
    };
    testProxy.handler.setPromiseResolveFor<'getInputState'>(
        'getInputState', {state: initialInputState});

    element = document.createElement('omnibox-popup-contextual-entrypoint');
    element.webuiShadowEnabled = true;
    element.inputState = initialInputState;
    document.body.appendChild(element);
    testProxy.initVisibilityPrefs();
    await microtasksFinished();
  });

  teardown(() => {
    loadTimeData.overrideValues({webuiContextMenuEnabled: false});
    // Restore the real `document.visibilityState`, which a test may override.
    delete (document as {visibilityState?: string}).visibilityState;
  });

  async function openMenu(): Promise<ContextualEntrypointAndMenuElement> {
    const menu = getMenu();
    menu.menuOpenDelayMs = 0;
    const opened = eventToPromise('context-menu-opened', menu);
    element.openContextMenu();
    await opened;
    return menu;
  }

  test('StaleTabSuggestionsResponseIsDropped', async () => {
    let resolveFirst: (value: {tabs: TabInfo[]}) => void = () => {};
    let resolveSecond: (value: {tabs: TabInfo[]}) => void = () => {};
    const pending = [
      new Promise<{tabs: TabInfo[]}>(resolve => resolveFirst = resolve),
      new Promise<{tabs: TabInfo[]}>(resolve => resolveSecond = resolve),
    ];
    testProxy.handler.setResultMapperFor(
        'getRecentTabs', () => pending.shift());
    const menu = getMenu();
    menu.dispatchEvent(new CustomEvent('request-tab-suggestions-load'));
    menu.dispatchEvent(new CustomEvent('request-tab-suggestions-load'));

    function tab(tabId: number): TabInfo {
      return {
        tabId,
        title: `Tab ${tabId}`,
        url: 'https://example.com',
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        lastActive: {internalValue: 0n},
        isLoading: false,
        recentTab: false,
      };
    }
    resolveSecond({tabs: [tab(2)]});
    await microtasksFinished();
    resolveFirst({tabs: [tab(1)]});
    await microtasksFinished();

    assertEquals(1, menu.tabSuggestions.length);
    assertEquals(2, menu.tabSuggestions[0]!.tabId);
  });

  test('HidingPageClosesMenuAndShrinksPopup', async () => {
    const menu = await openMenu();
    assertTrue(!!document.body.style.minHeight);

    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    await microtasksFinished();

    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });

  test('RemovingMenuShrinksPopup', async () => {
    const menu = await openMenu();
    assertTrue(!!document.body.style.minHeight);

    // Disallowing all inputs removes the menu without it reporting that it
    // closed.
    element.inputState = {...createDefaultInputState(), allowedInputTypes: []};
    await microtasksFinished();

    assertFalse(menu.isConnected);
    assertEquals('', document.body.style.minHeight);
  });

  test('ShowDropsInFlightTabSuggestions', async () => {
    let resolveTabs: (value: {tabs: TabInfo[]}) => void = () => {};
    testProxy.handler.setResultMapperFor(
        'getRecentTabs',
        () => new Promise<{tabs: TabInfo[]}>(resolve => resolveTabs = resolve));
    const menu = getMenu();
    menu.dispatchEvent(new CustomEvent('request-tab-suggestions-load'));
    await microtasksFinished();

    popupCallbackRouter.onShow();
    await microtasksFinished();
    resolveTabs({
      tabs: [{
        tabId: 7,
        title: 'Tab',
        url: 'https://example.com',
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        lastActive: {internalValue: 0n},
        isLoading: false,
        recentTab: true,
      }],
    });
    await microtasksFinished();

    assertEquals(TabSuggestionsState.NOT_STARTED, menu.tabSuggestionsState);
    assertEquals(0, menu.tabSuggestions.length);
  });

  test('RemovingElementShrinksPopup', async () => {
    await openMenu();
    assertTrue(!!document.body.style.minHeight);

    element.remove();
    assertEquals('', document.body.style.minHeight);
  });

  test('RendersMenuInsteadOfNativeMenuButton', () => {
    assertTrue(isVisible(getMenu()));
    assertFalse(
        isVisible($$(element, 'omnibox-popup-contextual-entrypoint-button')));
    assertEquals(getMenu(), element.getContextEntrypointElement());
  });

  test('UsesNativeMenuWithoutWebUIShadow', async () => {
    element.webuiShadowEnabled = false;
    await microtasksFinished();
    assertFalse(
        isVisible($$(element, 'cr-composebox-contextual-entrypoint-and-menu')));
    assertTrue(
        isVisible($$(element, 'omnibox-popup-contextual-entrypoint-button')));
  });

  test('MenuItemsRunBrowserActions', async () => {
    const menu = getMenu();
    menu.dispatchEvent(new CustomEvent('open-image-upload'));
    menu.dispatchEvent(new CustomEvent('open-file-upload'));
    menu.dispatchEvent(new CustomEvent('open-drive-upload'));
    menu.dispatchEvent(new CustomEvent(
        'tool-click', {detail: {toolMode: ToolMode.kDeepSearch}}));
    menu.dispatchEvent(new CustomEvent(
        'model-click', {detail: {model: ModelMode.kGeminiPro}}));
    await microtasksFinished();

    assertDeepEquals(
        [
          {inputType: InputType.kLensImage},
          {inputType: InputType.kLensFile},
          {inputType: InputType.kDrive},
          {tool: ToolMode.kDeepSearch},
          {model: ModelMode.kGeminiPro},
        ],
        popupHandler.getArgs('executeContextMenuAction'));
  });

  test('AddTabContextUsesContextMenuSource', async () => {
    testProxy.handler.setPromiseResolveFor('addTabContext', 'token');
    getMenu().dispatchEvent(new CustomEvent('add-tab-context', {
      detail: {id: 7, title: 'Tab', url: {url: 'https://example.com'}},
    }));
    const [tabId, delayUpload, source] =
        await testProxy.handler.whenCalled('addTabContext');
    assertEquals(7, tabId);
    assertFalse(delayUpload);
    assertEquals(TabAttachmentSource.kContextMenu, source);
  });

  test('AddTabContextFailureIsCaught', async () => {
    testProxy.handler.setPromiseRejectFor('addTabContext');
    getMenu().dispatchEvent(new CustomEvent('add-tab-context', {
      detail: {id: 7, title: 'Tab', url: {url: 'https://example.com'}},
    }));
    await testProxy.handler.whenCalled('addTabContext');
    // An unhandled rejection would fail the test.
    await microtasksFinished();
  });

  test('TabSuggestionsLoadIntoMenu', async () => {
    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
      tabs: [{
        tabId: 7,
        title: 'Tab',
        url: 'https://example.com',
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        lastActive: {internalValue: 0n},
        isLoading: false,
        recentTab: true,
      }],
    });
    const menu = getMenu();
    menu.dispatchEvent(new CustomEvent('request-tab-suggestions-load'));
    await testProxy.handler.whenCalled('getRecentTabs');
    await microtasksFinished();

    assertEquals(TabSuggestionsState.LOADED, menu.tabSuggestionsState);
    assertEquals(1, menu.tabSuggestions.length);
    assertEquals(7, menu.recentTabId);
  });

  test('TabSuggestionsLoadFailureStillLoads', async () => {
    testProxy.handler.setPromiseRejectFor('getRecentTabs');
    const menu = getMenu();
    menu.dispatchEvent(new CustomEvent('request-tab-suggestions-load'));
    await testProxy.handler.whenCalled('getRecentTabs');
    await microtasksFinished();

    assertEquals(TabSuggestionsState.LOADED, menu.tabSuggestionsState);
    assertEquals(0, menu.tabSuggestions.length);
  });

  test('ShowResetsTabSuggestions', async () => {
    testProxy.handler.setPromiseResolveFor<'getRecentTabs'>('getRecentTabs', {
      tabs: [{
        tabId: 7,
        title: 'Tab',
        url: 'https://example.com',
        showInCurrentTabChip: false,
        showInPreviousTabChip: false,
        lastActive: {internalValue: 0n},
        isLoading: false,
        recentTab: true,
      }],
    });
    const menu = getMenu();
    menu.dispatchEvent(new CustomEvent('request-tab-suggestions-load'));
    await microtasksFinished();
    assertEquals(TabSuggestionsState.LOADED, menu.tabSuggestionsState);
    assertEquals(1, menu.tabSuggestions.length);

    popupCallbackRouter.onShow();
    await microtasksFinished();
    assertEquals(TabSuggestionsState.NOT_STARTED, menu.tabSuggestionsState);
    // The menu doesn't show the previous show's tabs while it waits for new
    // ones.
    assertEquals(0, menu.tabSuggestions.length);
    assertEquals(null, menu.recentTabId);
  });

  test('HidingPageCancelsPendingOpen', async () => {
    let resolveTabs: (value: {tabs: TabInfo[]}) => void = () => {};
    testProxy.handler.setResultMapperFor(
        'getRecentTabs',
        () => new Promise<{tabs: TabInfo[]}>(resolve => resolveTabs = resolve));
    const menu = getMenu();
    // The menu waits for tab suggestions before opening.
    menu.menuOpenDelayMs = 100000;
    let opened = false;
    menu.addEventListener('context-menu-opened', () => opened = true);
    element.openContextMenu();
    await microtasksFinished();
    assertFalse(opened);

    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});
    document.dispatchEvent(new Event('visibilitychange'));
    resolveTabs({tabs: []});
    await microtasksFinished();

    assertFalse(opened);
    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });

  test('EntrypointClickDoesNotReachNativeMenuHosts', () => {
    let reached = false;
    element.addEventListener(
        'context-menu-entrypoint-click', () => reached = true);
    getMenu().fire('context-menu-entrypoint-click');
    assertFalse(reached);
  });

  test('OpenContextMenuOpensMenu', async () => {
    const menu = await openMenu();
    assertTrue(menu.$.menu.open);
    assertEquals(0, popupHandler.getCallCount('showContextMenu'));
    menu.closeMenu();
  });

  test('ClosingMenuShrinksPopup', async () => {
    const menu = await openMenu();
    assertTrue(!!document.body.style.minHeight);

    const closed = eventToPromise('context-menu-closed', menu);
    menu.closeMenu();
    await closed;

    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });

  test('HidingEntrypointShrinksPopup', async () => {
    const menu = await openMenu();
    assertTrue(!!document.body.style.minHeight);

    // Closing the dropdown removes the entrypoint, and the menu with it,
    // without the menu reporting that it closed.
    element.dropdownIsVisible = false;
    await microtasksFinished();

    assertFalse(menu.isConnected);
    assertEquals('', document.body.style.minHeight);
  });

  test('MenuOpenedWhileHiddenIsClosed', async () => {
    const menu = getMenu();
    menu.menuOpenDelayMs = 0;
    // The popup was hidden before the menu finished opening.
    Object.defineProperty(
        document, 'visibilityState', {value: 'hidden', configurable: true});
    const closed = eventToPromise('context-menu-closed', menu);
    element.openContextMenu();
    await closed;

    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });

  test('GetTabPreviewFetchesPreview', async () => {
    testProxy.handler.setPromiseResolveFor(
        'getTabPreview', {previewDataUrl: 'data:image/png;base64,AA=='});
    const preview = new Promise<string>(resolve => {
      getMenu().dispatchEvent(new CustomEvent('get-tab-preview', {
        detail: {tabId: 7, onPreviewFetched: resolve},
      }));
    });
    assertEquals(7, await testProxy.handler.whenCalled('getTabPreview'));
    assertEquals('data:image/png;base64,AA==', await preview);
  });

  test('WaitForTabLoadReturnsFavicon', async () => {
    testProxy.handler.setPromiseResolveFor(
        'waitForTabFaviconLoad',
        {faviconDataUrl: 'data:image/png;base64,AA=='});
    const favicon = new Promise<string|undefined>(resolve => {
      getMenu().dispatchEvent(new CustomEvent('wait-for-tab-load', {
        detail: {tabId: 7, onTabLoaded: resolve},
      }));
    });
    assertEquals(
        7, await testProxy.handler.whenCalled('waitForTabFaviconLoad'));
    assertEquals('data:image/png;base64,AA==', await favicon);
  });

  test('OpensMenuModallyOutsideUnboundedHost', () => {
    const menu = getMenu();
    assertFalse(menu.nonModal);
    assertFalse(menu.useScreenBounds);
  });

  test('PassesScreenOriginFromBrowserToMenu', async () => {
    const menu = getMenu();
    // Without an origin from the browser, the menu uses the window's.
    assertEquals(null, menu.screenOrigin);

    popupCallbackRouter.setScreenOrigin({x: 120, y: 80});
    await microtasksFinished();
    assertDeepEquals({x: 120, y: 80}, menu.screenOrigin);
    assertDeepEquals({x: 120, y: 80}, menu.$.menu.screenOrigin);

    popupCallbackRouter.setScreenOrigin({x: 300, y: 80});
    await microtasksFinished();
    assertDeepEquals({x: 300, y: 80}, menu.$.menu.screenOrigin);
  });

  test('RepositionsOpenMenuWhenScreenOriginChanges', async () => {
    element.webuiShadowEnabled = false;
    const host = document.createElement('div');
    host.setAttribute('unbounded', '');
    host.style.position = 'relative';
    host.style.top = '40px';
    host.style.left = '60px';
    host.style.width = '400px';
    document.body.appendChild(host);
    host.appendChild(element);
    await microtasksFinished();

    const origScreen = window.screen;
    let menu: ContextualEntrypointAndMenuElement|null = null;
    try {
      Object.defineProperty(window, 'screen', {
        configurable: true,
        value: {
          availLeft: 0,
          availTop: 0,
          availWidth: 1200,
          availHeight: 800,
        },
      });

      // Near the top of the screen: plenty of room below the anchor.
      popupCallbackRouter.setScreenOrigin({x: 100, y: 100});
      await microtasksFinished();

      menu = await openMenu();
      const anchor = menu.getMenuAnchor()!;
      const dialog = menu.$.menu.getDialog();
      assertTrue(isVisible(dialog));
      let anchorRect = anchor.getBoundingClientRect();
      let dialogRect = dialog.getBoundingClientRect();
      assertTrue(dialogRect.top >= anchorRect.bottom - 1);

      // Shifting `screenOrigin` near the bottom of the screen without resizing
      // repositions the open menu above the anchor.
      popupCallbackRouter.setScreenOrigin({x: 100, y: 720});
      await microtasksFinished();
      await menu.updateComplete;
      await microtasksFinished();

      assertTrue(menu.$.menu.open);
      assertTrue(isVisible(dialog));
      anchorRect = anchor.getBoundingClientRect();
      dialogRect = dialog.getBoundingClientRect();
      assertTrue(dialogRect.bottom <= anchorRect.top + 1);
    } finally {
      menu?.closeMenu();
      Object.defineProperty(window, 'screen', {
        configurable: true,
        value: origScreen,
      });
    }
  });

  test('UnboundedHostOpensMenuInPlace', async () => {
    // The omnibox hosted in an unbounded element, e.g. in the location bar.
    // The unbounded host draws its own shadow, so `webuiShadowEnabled` is
    // false there, yet the WebUI menu still opens in place.
    element.webuiShadowEnabled = false;
    const host = document.createElement('div');
    host.setAttribute('unbounded', '');
    host.style.position = 'relative';
    host.style.top = '40px';
    host.style.left = '60px';
    host.style.width = '400px';
    document.body.appendChild(host);
    host.appendChild(element);
    await microtasksFinished();

    const menu = getMenu();
    assertTrue(menu.nonModal);
    assertTrue(menu.useScreenBounds);

    await openMenu();
    const dialog = menu.$.menu.getDialog();

    // `ContextMenuExpander` pins the host without growing it or the document.
    assertEquals('fixed', host.style.position);
    assertEquals('', host.style.minHeight);
    assertEquals('', document.body.style.minHeight);
    const anchor = menu.getMenuAnchor()!;
    assertTrue(menu.$.menu.open);
    assertEquals('', dialog.style.opacity);
    assertTrue(isVisible(dialog));
    assertFalse(dialog.matches(':modal'));
    const anchorRect = anchor.getBoundingClientRect();
    const dialogRect = dialog.getBoundingClientRect();
    assertTrue(Math.abs(dialogRect.left - anchorRect.left) <= 1);
    assertTrue(Math.abs(dialogRect.top - anchorRect.bottom) <= 1);

    // Clicking the entrypoint again closes the non-modal menu and restores
    // the host's style.
    const closed = eventToPromise('context-menu-closed', menu);
    anchor.click();
    await closed;
    assertFalse(menu.$.menu.open);
    assertEquals('relative', host.style.position);
  });

  test('HidingDropdownClosesMenu', async () => {
    const menu = await openMenu();
    assertTrue(menu.$.menu.open);
    assertTrue(!!document.body.style.minHeight);

    element.dropdownIsVisible = false;
    await microtasksFinished();
    assertFalse(menu.$.menu.open);
    assertEquals('', document.body.style.minHeight);
  });
});
