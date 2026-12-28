// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// For composebox tests related to tools, secondary inputs (voice, drag/drop).
import 'chrome://contextual-tasks/app.js';

import type {ContextualTasksAppElement} from 'chrome://contextual-tasks/app.js';
import type {PageRemote} from 'chrome://contextual-tasks/contextual_tasks.mojom-webui.js';
import type {ContextualTasksInnerComposeboxElement} from 'chrome://contextual-tasks/contextual_tasks_inner_composebox.js';
import {ToolbarBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_toolbar_browser_proxy.js';
import type {ComposeboxFile} from 'chrome://resources/cr_components/composebox/common.js';
import {PageHandlerRemote as ComposeboxPageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import type {ComposeboxMatchElement} from 'chrome://resources/cr_components/composebox/composebox_match.js';
import {ComposeboxProxyImpl} from 'chrome://resources/cr_components/composebox/composebox_proxy.js';
import {ContextUploadStatus, ToolMode} from 'chrome://resources/cr_components/composebox/composebox_query.mojom-webui.js';
import {WindowProxy} from 'chrome://resources/cr_components/composebox/window_proxy.js';
import {GlowAnimationState} from 'chrome://resources/cr_components/search/constants.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {PageRemote as SearchboxPageRemote} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {UnguessableToken} from 'chrome://resources/mojo/mojo/public/mojom/base/unguessable_token.mojom-webui.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {MockInputState} from 'chrome://webui-test/cr_components/searchbox/searchbox_test_utils.js';
import {MockTimer} from 'chrome://webui-test/mock_timer.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertStyle, disableAnimationsRecursively, FAKE_TOKEN_STRING, fixtureUrl, getSubmitButton, getSubmitContainer, installMock, setupTestHandler, simulateUserInput} from './contextual_tasks_test_utils.js';
import type {TestContextualTasksPageHandler} from './test_contextual_tasks_browser_proxy.js';
import {TestToolbarBrowserProxy} from './test_contextual_tasks_browser_proxy.js';
import {ADD_FILE_CONTEXT_FN, setupAutocompleteResults, uploadFileAndVerify} from './test_searchbox_utils.js';

// Checks if suggestions container is rendered yet.
function checkIfCanFindSuggestionsContainer(
    contextualTasksApp: ContextualTasksAppElement, canFind: boolean) {
  const suggestions = contextualTasksApp.$.composebox.shadowRoot.querySelector(
      '#contextualTasksSuggestionsContainer');

  if (canFind) {
    assertTrue(!!suggestions, 'Suggestions container should be present in DOM');
  } else {
    assertEquals(
        null, suggestions, 'Suggestions container should not be in DOM');
  }
}

let contextualTasksApp: ContextualTasksAppElement;
let composebox: ContextualTasksInnerComposeboxElement;
let testHandler: TestContextualTasksPageHandler;
let callbackRouterRemote: PageRemote;
let mockComposeboxPageHandler: TestMock<ComposeboxPageHandlerRemote>&
    ComposeboxPageHandlerRemote;
let mockSearchboxPageHandler: TestMock<SearchboxPageHandlerRemote>&
    SearchboxPageHandlerRemote;
let searchboxCallbackRouterRemote: SearchboxPageRemote;
let mockTimer: MockTimer;

async function setActiveTool(tool: ToolMode) {
  searchboxCallbackRouterRemote.onInputStateChanged({
    ...new MockInputState(),
    activeTool: tool,
  });
  await searchboxCallbackRouterRemote.$.flushForTesting();
  await microtasksFinished();
}

// Captured once, before any test overrides these values.
const defaultLoadTimeData = {
  friendlyZeroStateGaiaName:
      loadTimeData.getString('friendlyZeroStateGaiaName'),
  enableNativeZeroStateSuggestions:
      loadTimeData.getBoolean('enableNativeZeroStateSuggestions'),
  showOnboardingTooltip: loadTimeData.getBoolean('showOnboardingTooltip'),
  isOnboardingTooltipDismissCountBelowCap:
      loadTimeData.getBoolean('isOnboardingTooltipDismissCountBelowCap'),
  composeboxShowOnboardingTooltipSessionImpressionCap: loadTimeData.getInteger(
      'composeboxShowOnboardingTooltipSessionImpressionCap'),
  composeboxShowOnboardingTooltipImpressionDelay:
      loadTimeData.getInteger('composeboxShowOnboardingTooltipImpressionDelay'),
  suggestionActivityLink: loadTimeData.getString('suggestionActivityLink'),
  contextMenuAnimationLimitingEnabled:
      loadTimeData.getBoolean('contextMenuAnimationLimitingEnabled'),
};

// Registers the hooks shared by the suites below, which are separate so that
// each one can run as its own browser test.
function installComposeboxZeroStateTestHooks() {
  let windowProxy: TestMock<WindowProxy>;

  setup(async () => {
    const win = window as unknown as {
      chrome: {
        histograms?: Pick<
                      typeof chrome.histograms,
                      'recordEnumerationValue'|'recordUserAction'|
                      'recordBoolean'>,
      },
    };

    if (!win.chrome) {
      win.chrome = {};
    }

    if (!win.chrome.histograms) {
      win.chrome.histograms = {
        recordEnumerationValue: () => {},
        recordUserAction: () => {},
        recordBoolean: () => {},
      };
    }

    document.body.innerHTML = window.trustedTypes!.emptyHTML;

    mockTimer = new MockTimer();

    loadTimeData.overrideValues({
      ...defaultLoadTimeData,
      composeboxSmartTabSharingVisible: false,
      contextManagementInComposeboxEnabled: false,
      enableComposeboxJumpFix: false,
      composeboxShowTypedSuggest: true,
      composeboxShowZps: true,
      enableBasicModeZOrder: true,
      composeboxShowContextMenu: true,
      forcedEmbeddedPageHost: '',
      tabFaviconChipsToCoinsEnabled: false,
    });

    const testSetup = setupTestHandler(fixtureUrl);
    testHandler = testSetup.handler;
    callbackRouterRemote = testSetup.callbackRouterRemote;
    ToolbarBrowserProxyImpl.setInstance(new TestToolbarBrowserProxy());

    mockComposeboxPageHandler = TestMock.fromClass(ComposeboxPageHandlerRemote);
    mockComposeboxPageHandler.setResultFor(
        'getSmartTabSharingActive', Promise.resolve({active: false}));
    mockComposeboxPageHandler.setResultFor(
        'canShowNextboxAnimation', Promise.resolve({canShow: true}));
    mockSearchboxPageHandler = TestMock.fromClass(SearchboxPageHandlerRemote);
    mockSearchboxPageHandler.setResultFor(
        'getPageClassification',
        Promise.resolve({metricSource: 'CO_BROWSING_COMPOSEBOX'}));
    const searchboxCallbackRouter = new SearchboxPageCallbackRouter();
    searchboxCallbackRouterRemote =
        searchboxCallbackRouter.$.bindNewPipeAndPassRemote();
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockComposeboxPageHandler, mockSearchboxPageHandler,
        searchboxCallbackRouter));

    contextualTasksApp = document.createElement('contextual-tasks-app');
    await customElements.whenDefined('contextual-tasks-app');
    document.body.appendChild(contextualTasksApp);

    await contextualTasksApp.updateComplete;
    await microtasksFinished();

    window.dispatchEvent(new MessageEvent('message', {
      data: 'domContentLoaded',
    }));
    await contextualTasksApp.updateComplete;
    await microtasksFinished();

    disableAnimationsRecursively(contextualTasksApp);

    composebox = contextualTasksApp.$.composebox.$.composebox;

    windowProxy = installMock(WindowProxy);
    windowProxy.setResultFor('setTimeout', 0);

    windowProxy.setResultFor('matchMedia', {
      matches: false,
      addEventListener: () => {},
      removeEventListener: () => {},
    });

    searchboxCallbackRouterRemote.onInputStateChanged(new MockInputState());
    await searchboxCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    // mockTimer.install() is NOT called here because many tests use real
    // setTimeout via microtasksFinished(). Tests that need it should call it
    // themselves after setup is done.
  });

  teardown(() => {
    mockTimer.uninstall();
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });
}

suite('ContextualTasksComposeboxZeroStateTest SuggestionsAndAnimations', () => {
  installComposeboxZeroStateTestHooks();

  test(
      'suggestions show correctly in side panel zero state based on loading',
      async () => {
        testHandler.setIsShownInTab(false);

        callbackRouterRemote.onZeroStateChange(true);
        callbackRouterRemote.onSidePanelStateChanged();

        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        contextualTasksApp.setEnableNativeZeroStateSuggestionsForTesting(false);

        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        assertStyle(contextualTasksApp.$.composebox, 'bottom', '0px');

        checkIfCanFindSuggestionsContainer(
            contextualTasksApp, /*canFind=*/ false);

        contextualTasksApp.setEnableNativeZeroStateSuggestionsForTesting(true);

        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        assertStyle(
            contextualTasksApp.$.composebox, 'bottom', '30px',
            'bottom should be 30px');

        contextualTasksApp.$.composebox.setIsLoadingForTesting(true);
        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();
        checkIfCanFindSuggestionsContainer(
            contextualTasksApp, /*canFind=*/ true);
        const firstMatch =
            contextualTasksApp.$.composebox.shadowRoot
                .querySelector<HTMLElement>(
                    '#contextualTasksSuggestionsContainer')!.shadowRoot!
                .querySelector<ComposeboxMatchElement>('#match0');
        assertTrue(!!firstMatch, 'First suggestion match should exist');
        assertTrue(!!firstMatch.$.textContainer);
        assertStyle(
            firstMatch.$.textContainer, 'animation-duration', '2s',
            'When in loading side panel but in zero-state, suggestions\
                should be in loading state');

        contextualTasksApp.$.composebox.setIsLoadingForTesting(false);
        await contextualTasksApp.$.composebox.updateComplete;
        await firstMatch.updateComplete;
        await microtasksFinished();

        assertStyle(
            firstMatch.$.textContainer, 'animation', 'none',
            'When not in loading side panel zero-state,\
                suggestions should be normal');

        callbackRouterRemote.onZeroStateChange(false);

        await callbackRouterRemote.$.flushForTesting();
        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        assertTrue(
            contextualTasksApp.$.composebox.shadowRoot
                .querySelector<HTMLElement>(
                    '#contextualTasksSuggestionsContainer')!.hidden,
            'Dropdown should be hidden when NOT in zero state',
        );
      });

  test(
      'suggestions show correctly in full tab zero state based on loading',
      async () => {
        testHandler.setIsShownInTab(true);

        callbackRouterRemote.onZeroStateChange(true);
        callbackRouterRemote.onSidePanelStateChanged();

        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        contextualTasksApp.setEnableNativeZeroStateSuggestionsForTesting(false);

        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        checkIfCanFindSuggestionsContainer(
            contextualTasksApp, /*canFind=*/ false);

        contextualTasksApp.setEnableNativeZeroStateSuggestionsForTesting(true);

        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        checkIfCanFindSuggestionsContainer(
            contextualTasksApp, /*canFind=*/ true);
        assertStyle(
            contextualTasksApp.$.flexCenterContainer, 'top', '88px',
            'top should be 88px');

        contextualTasksApp.$.composebox.setIsLoadingForTesting(true);
        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();
        checkIfCanFindSuggestionsContainer(
            contextualTasksApp, /*canFind=*/ true);
        const firstMatch =
            contextualTasksApp.$.composebox.shadowRoot
                .querySelector<HTMLElement>(
                    '#contextualTasksSuggestionsContainer')!.shadowRoot!
                .querySelector<ComposeboxMatchElement>('#match0');
        assertTrue(!!firstMatch, 'First suggestion match should exist');
        assertTrue(!!firstMatch.$.textContainer);

        assertStyle(
            firstMatch.$.textContainer, 'animation-duration', '2s',
            'When in loading full tab zero-state,\
                suggestions should be in loading state');
        contextualTasksApp.$.composebox.setIsLoadingForTesting(false);
        await contextualTasksApp.$.composebox.updateComplete;
        await firstMatch.updateComplete;
        await microtasksFinished();

        assertStyle(
            firstMatch.$.textContainer, 'animation', 'none',
            'When not in loading full tab but in zero-state,\
                suggestions should be normal');

        callbackRouterRemote.onZeroStateChange(false);

        await callbackRouterRemote.$.flushForTesting();
        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        assertTrue(
            contextualTasksApp.$.composebox.shadowRoot
                .querySelector<HTMLElement>(
                    '#contextualTasksSuggestionsContainer')!.hidden,
            'Dropdown should be hidden when NOT in zero state',
        );
      });

  test('no suggestions in zero state when inNlm is true', async () => {
    testHandler.setIsShownInTab(true);

    callbackRouterRemote.onZeroStateChange(true);
    callbackRouterRemote.onSidePanelStateChanged();

    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    contextualTasksApp.setEnableNativeZeroStateSuggestionsForTesting(true);
    await contextualTasksApp.$.composebox.updateComplete;
    await microtasksFinished();

    checkIfCanFindSuggestionsContainer(contextualTasksApp, /*canFind=*/ true);

    contextualTasksApp.setInNlmForTesting(true);
    await contextualTasksApp.updateComplete;
    await contextualTasksApp.$.composebox.updateComplete;
    await microtasksFinished();

    assertTrue(
        contextualTasksApp.$.composebox.shadowRoot
            .querySelector<HTMLElement>(
                '#contextualTasksSuggestionsContainer')!.hidden,
        'Dropdown should be hidden when in NLM mode',
    );
  });

  test(
      'zero state animation states apply when zero state changes', async () => {
        loadTimeData.overrideValues({
          friendlyZeroStateGaiaName: 'Test Name',
        });

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        contextualTasksApp = document.createElement('contextual-tasks-app');
        await customElements.whenDefined('contextual-tasks-app');
        document.body.appendChild(contextualTasksApp);
        await contextualTasksApp.updateComplete;
        await microtasksFinished();

        // Remove the webview immediately to permanently prevent background
        // loadabort and loadstart events from polluting the reactive tracking
        // states during this test.
        contextualTasksApp.$.threadFrame.remove();
        await microtasksFinished();

        // Force the internal component state to represent a fully loaded,
        // non-zero state AI page.
        contextualTasksApp.setIsInitialFrameLoadForTesting(false);
        contextualTasksApp.setIsAiPageForTesting(true);
        contextualTasksApp.setPendingUrlForTesting('');

        // Verify starting baseline (no zero state).
        callbackRouterRemote.onZeroStateChange(false);
        await callbackRouterRemote.$.flushForTesting();
        await contextualTasksApp.updateComplete;
        await microtasksFinished();

        assertFalse(
            contextualTasksApp.classList.contains('play-zero-state'),
            'Baseline state should not have zero-state animations');

        let expandAnimationCalled = false;
        contextualTasksApp.$.composebox.startExpandAnimation = () => {
          expandAnimationCalled = true;
          return Promise.resolve();
        };

        // Trigger the zero-state transition. This directly manipulates the
        // reactive properties and safely forces Lit to schedule an updated()
        // lifecycle tick.
        callbackRouterRemote.onZeroStateChange(true);
        await callbackRouterRemote.$.flushForTesting();
        window.dispatchEvent(new MessageEvent('message', {
          data: 'domContentLoaded',
        }));
        await contextualTasksApp.updateComplete;
        await microtasksFinished();

        // The animation class addition is safely wrapped in a
        // requestAnimationFrame to guarantee layout repaints have initialized.
        // Wait for it.
        await new Promise(resolve => requestAnimationFrame(resolve));
        await new Promise(resolve => requestAnimationFrame(resolve));

        // Decisively verify the component orchestrated the CSS layout classes.
        assertTrue(
            contextualTasksApp.classList.contains('play-zero-state'),
            'Host container should have play-zero-state class applied');
        assertTrue(
            contextualTasksApp.$.composebox.classList.contains(
                'play-zero-state'),
            'Composebox element should have play-zero-state class applied');
        assertTrue(
            expandAnimationCalled,
            'Companion expand animation track should be triggered');
      });

  test(
      'zero state animation on subsequent navigation only plays once',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        contextualTasksApp = document.createElement('contextual-tasks-app');
        await customElements.whenDefined('contextual-tasks-app');
        document.body.appendChild(contextualTasksApp);
        await contextualTasksApp.updateComplete;
        await microtasksFinished();

        // 1. Finish initial load.
        window.dispatchEvent(new MessageEvent('message', {
          data: 'domContentLoaded',
        }));
        await contextualTasksApp.updateComplete;
        await microtasksFinished();

        // Now, isInitialFrameLoad_ is false, so it's a subsequent navigation.
        contextualTasksApp.setIsInitialFrameLoadForTesting(false);

        // Spy on playZeroStateAnimations_
        let playCount = 0;
        contextualTasksApp.setPlayZeroStateAnimationsForTesting(() => {
          playCount++;
        });

        // 2. Simulate subsequent top level navigation to zero-state AI page.
        const mockEvent = {
          url: 'https://google.com/?gsc=2',
          isTopLevel: true,
        } as unknown as chrome.webviewTag.LoadStartEvent;

        // Set up the browser proxy handler to return zero state and AI page.
        testHandler.setIsAiPage(true);
        testHandler.setIsZeroState(true);

        // Trigger top-level navigation (which is async and
        // awaits isAiPage/isZeroState).
        const navPromise =
            contextualTasksApp.onThreadFrameTopLevelNavigationForTesting(
                mockEvent);

        // Before the navigation async IPCs resolve, check:
        // isDomContentLoaded_ should be reset to false.
        assertFalse(contextualTasksApp.getIsDomContentLoadedForTesting());

        // Wait for the navigation handler to complete.
        await navPromise;
        await microtasksFinished();

        // Since isDomContentLoaded_ was reset to false,
        // playZeroStateAnimations_ should NOT have been called yet.
        assertEquals(0, playCount);

        // 3. Now send the domContentLoaded event when the frame finishes
        // loading.
        window.dispatchEvent(new MessageEvent('message', {
          data: 'domContentLoaded',
        }));
        await contextualTasksApp.updateComplete;
        await microtasksFinished();

        // The animation should have been triggered exactly once.
        assertEquals(1, playCount);
      });
});

suite('ContextualTasksComposeboxZeroStateTest DropdownTooltipAndFocus', () => {
  installComposeboxZeroStateTestHooks();

  test('SuggestionsHiddenWhenDropdownNotShown', async () => {
    loadTimeData.overrideValues({
      composeboxShowTypedSuggest: false,
      enableNativeZeroStateSuggestions: true,
    });

    // Re-create the app to ensure it picks up the new loadTimeData values.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    contextualTasksApp = document.createElement('contextual-tasks-app');
    await customElements.whenDefined('contextual-tasks-app');
    document.body.appendChild(contextualTasksApp);
    await contextualTasksApp.updateComplete;
    await microtasksFinished();

    window.dispatchEvent(new MessageEvent('message', {
      data: 'domContentLoaded',
    }));
    await contextualTasksApp.updateComplete;
    await microtasksFinished();

    disableAnimationsRecursively(contextualTasksApp);
    composebox = contextualTasksApp.$.composebox.$.composebox;

    testHandler.setIsShownInTab(true);

    callbackRouterRemote.onZeroStateChange(true);
    callbackRouterRemote.onSidePanelStateChanged();

    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    const contextualComposebox = contextualTasksApp.$.composebox;
    await contextualComposebox.updateComplete;
    await composebox.updateComplete;

    const suggestionsContainer =
        contextualComposebox.shadowRoot.querySelector<HTMLElement>(
            '#contextualTasksSuggestionsContainer')!;
    assertTrue(!!suggestionsContainer, 'Suggestions container should exist');

    // Initial state: No matches yet, so show-dropdown should be false.
    assertFalse(
        composebox.hasAttribute('show-dropdown'),
        'Dropdown should not be shown initially');
    assertEquals(
        'none', getComputedStyle(suggestionsContainer).display,
        'Suggestions should be hidden when dropdown is not shown');

    // Add a file.
    const file = new File(['foo'], 'foo.pdf', {type: 'application/pdf'});
    await uploadFileAndVerify(
        FAKE_TOKEN_STRING, file, composebox, mockSearchboxPageHandler);

    // Provide ZPS matches (empty query).
    await setupAutocompleteResults(
        searchboxCallbackRouterRemote, composebox.activeQueryId, '', mockTimer);
    await contextualComposebox.updateComplete;
    await composebox.updateComplete;

    // show-dropdown should be true now because we have ZPS matches and no
    // input.
    assertTrue(
        composebox.hasAttribute('show-dropdown'),
        'Dropdown should be shown with ZPS matches after adding a file');

    // The suggestions container should be visible.
    assertNotEquals(
        'none', getComputedStyle(suggestionsContainer).display,
        'Suggestions should be visible when dropdown is shown');

    // Simulate typing.
    const inputElement = composebox.getInputElement().inputElement;
    simulateUserInput(inputElement, 'test');

    // Provide typed matches.
    await setupAutocompleteResults(
        searchboxCallbackRouterRemote, composebox.activeQueryId, 'test',
        mockTimer);
    await contextualComposebox.updateComplete;
    await composebox.updateComplete;

    // show-dropdown should be false because typed suggest is disabled.
    assertFalse(
        composebox.hasAttribute('show-dropdown'),
        'Dropdown should hide when typing and typed suggest is disabled');

    // The CSS rule should hide the suggestions container.
    assertEquals(
        'none', getComputedStyle(suggestionsContainer).display,
        'Suggestions should be hidden via CSS when dropdown is hidden');
  });

  // <if expr="not is_android">
  test('TooltipImpressionTimerResetsOnHide', async () => {
    loadTimeData.overrideValues({
      showOnboardingTooltip: true,
      isOnboardingTooltipDismissCountBelowCap: true,
      composeboxShowOnboardingTooltipSessionImpressionCap: 10,
      composeboxShowOnboardingTooltipImpressionDelay: 3000,
    });

    // Re-create the app to ensure it picks up the new loadTimeData values.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    contextualTasksApp = document.createElement('contextual-tasks-app');
    await customElements.whenDefined('contextual-tasks-app');
    document.body.appendChild(contextualTasksApp);
    await contextualTasksApp.updateComplete;
    await microtasksFinished();

    window.dispatchEvent(new MessageEvent('message', {
      data: 'domContentLoaded',
    }));
    await contextualTasksApp.updateComplete;
    await microtasksFinished();

    mockTimer.install();

    const composeboxElement = contextualTasksApp.$.composebox;
    contextualTasksApp.numberOfTimesTooltipShownForTesting = 0;
    contextualTasksApp.userDismissedTooltipForTesting = false;

    const innerComposebox = composeboxElement.$.composebox;
    // Mock existence of chip.
    innerComposebox.getHasAutomaticActiveTabChipToken = () => true;
    innerComposebox.getAutomaticActiveTabChipElement = () =>
        document.createElement('div');

    // Show tooltip.
    contextualTasksApp.updateTooltipVisibilityForTesting();
    const tooltip = contextualTasksApp.shadowRoot.querySelector(
        'contextual-tasks-onboarding-tooltip');
    assertTrue(!!tooltip);
    assertTrue(tooltip.shouldShow);

    // Advance time partially.
    mockTimer.tick(1000);
    assertEquals(0, contextualTasksApp.numberOfTimesTooltipShownForTesting);

    // Hide tooltip (e.g. chip disappears).
    innerComposebox.getHasAutomaticActiveTabChipToken = () => false;
    contextualTasksApp.updateTooltipVisibilityForTesting();
    assertFalse(tooltip.shouldShow);

    // Advance past original deadline.
    mockTimer.tick(5000);
    // Should NOT have incremented because timer was cleared.
    assertEquals(0, contextualTasksApp.numberOfTimesTooltipShownForTesting);
  });
  // </if>

  test(
      'on focus out does not set animation state as none \
        when submitting or listening',
      async () => {
        const composebox = contextualTasksApp.$.composebox.$.composebox;

        composebox.animationState = GlowAnimationState.SUBMITTING;
        composebox.fire('composebox-focus-out');
        await microtasksFinished();
        assertEquals(composebox.animationState, GlowAnimationState.SUBMITTING);

        composebox.animationState = GlowAnimationState.LISTENING;
        composebox.fire('composebox-focus-out');
        await microtasksFinished();
        assertEquals(composebox.animationState, GlowAnimationState.LISTENING);
      });

  test('on focus out sets animation state as none otherwise', async () => {
    const composebox = contextualTasksApp.$.composebox.$.composebox;
    composebox.animationState = GlowAnimationState.EXPANDING;
    composebox.fire('composebox-focus-out');
    await microtasksFinished();
    assertEquals(composebox.animationState, GlowAnimationState.NONE);
  });
});

suite('ContextualTasksComposeboxZeroStateTest AimLayoutAndUploads', () => {
  installComposeboxZeroStateTestHooks();

  test(
      'side panel handles AIM queries to show side panel zero state correctly',
      async () => {
        testHandler.setIsShownInTab(false);

        callbackRouterRemote.onZeroStateChange(false);
        callbackRouterRemote.onSidePanelStateChanged();

        await callbackRouterRemote.$.flushForTesting();
        await contextualTasksApp.updateComplete;
        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        assertStyle(
            contextualTasksApp.$.composeboxHeader, 'font-size', '28px',
            'When in side panel non-zero-state, composebox header font-size');
        assertStyle(
            contextualTasksApp.$.composebox.$.composebox, 'min-width', '200px',
            'When in side panel non-zero-state, composebox min-width');

        callbackRouterRemote.onZeroStateChange(true);
        await callbackRouterRemote.$.flushForTesting();

        await contextualTasksApp.updateComplete;
        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        assertStyle(
            contextualTasksApp.$.composebox.$.composeboxContainer, 'position',
            'relative');
        assertStyle(
            contextualTasksApp.$.composebox.$.composeboxContainer,
            'margin-bottom', '0px',
            'When in side panel zero-state, composebox wrapper margin');
        assertStyle(
            contextualTasksApp.$.composebox, 'position', 'relative',
            'When in side panel zero-state, composebox position');

        callbackRouterRemote.onZeroStateChange(false);
        await callbackRouterRemote.$.flushForTesting();

        await contextualTasksApp.updateComplete;
        await contextualTasksApp.$.composebox.updateComplete;
        await microtasksFinished();

        assertStyle(
            contextualTasksApp.$.composebox.$.composeboxContainer, 'position',
            'relative', 'When returning to side panel non-zero-state,\
                  composebox wrapper position');
        assertStyle(
            contextualTasksApp.$.composebox.$.composeboxContainer,
            'margin-bottom', '30px',
            'When returning to side panel non-zero-state,\
                  composebox wrapper margin');
        assertStyle(
            contextualTasksApp.$.composebox, 'position', 'relative',
            'When returning to side panel non-zero-state,\
                  composebox position');
      });

  test('full tab handles AIM queries to show 0 state correctly', async () => {
    testHandler.setIsShownInTab(true);

    callbackRouterRemote.onZeroStateChange(false);
    callbackRouterRemote.onSidePanelStateChanged();
    await callbackRouterRemote.$.flushForTesting();
    await contextualTasksApp.updateComplete;
    await contextualTasksApp.$.composebox.updateComplete;
    await microtasksFinished();

    assertStyle(
        contextualTasksApp.$.composebox.$.composebox, 'min-width', '0px',
        'When in full tab mode non-zero-state, composebox min-width');
    assertStyle(
        contextualTasksApp.$.composeboxHeader, 'font-size', '32px',
        'When in full tab mode non-zero-state, composebox header font-size');

    callbackRouterRemote.onZeroStateChange(true);
    await callbackRouterRemote.$.flushForTesting();

    await contextualTasksApp.updateComplete;
    await contextualTasksApp.$.composebox.updateComplete;
    await microtasksFinished();

    assertStyle(
        contextualTasksApp.$.composebox.$.composeboxContainer, 'position',
        'relative',
        'When in full tab mode zero-state, composebox wrapper position');
    assertStyle(
        contextualTasksApp.$.composebox.$.composeboxContainer, 'margin-bottom',
        '0px', 'When in full tab mode zero-state, composebox wrapper margin');
    assertStyle(
        contextualTasksApp.$.composebox, 'position', 'relative',
        'When in full tab mode zero-state, composebox wrapper position');

    callbackRouterRemote.onZeroStateChange(false);
    await callbackRouterRemote.$.flushForTesting();

    await contextualTasksApp.updateComplete;
    await contextualTasksApp.$.composebox.updateComplete;
    await microtasksFinished();

    assertStyle(
        contextualTasksApp.$.composebox.$.composeboxContainer, 'position',
        'relative', 'When returning to full tab mode non-zero-state,\
              composebox wrapper position');
    assertStyle(
        contextualTasksApp.$.composebox.$.composeboxContainer, 'margin-bottom',
        '30px', 'When returning to full tab non-zero-state,\
              composebox wrapper margin');
    assertStyle(
        contextualTasksApp.$.composebox, 'position', 'relative',
        'When returning to full tab mode non-zero-state,\
              composebox position');
  });

  test(
      'Upload status is tracked properly when adding file via browser',
      async () => {
        const fileInfo = {
          fileName: 'test-image.png',
          mimeType: 'image/png',
          imageDataUrl: 'data:image/png;base64,xxxx',
          isDeletable: true,
          selectionTime: new Date(),
        };
        mockSearchboxPageHandler.setResultFor(
            ADD_FILE_CONTEXT_FN, Promise.resolve({token: FAKE_TOKEN_STRING}));
        composebox.addFileContextFromBrowser(FAKE_TOKEN_STRING, fileInfo);

        searchboxCallbackRouterRemote.onContextualInputStatusChanged(
            FAKE_TOKEN_STRING,
            ContextUploadStatus.kProcessingSuggestSignalsReady,
            /*error_type=*/ null,
        );
        await searchboxCallbackRouterRemote.$.flushForTesting();

        await composebox.updateComplete;
        await microtasksFinished();

        const remaining = composebox.pendingUploads;

        assertEquals(1, remaining.size, 'Pending uploads should increase');
        assertTrue(
            remaining.has(FAKE_TOKEN_STRING),
            'The set should contain our specific UUID');

        assertFalse(
            composebox.fileUploadsComplete,
            'fileUploadsComplete should be false');

        const submitButton = getSubmitButton(composebox);

        assertTrue(!!submitButton, 'Submit button should exist');
        assertTrue(submitButton?.disabled, 'Submit button should be disabled');
        // Simulate tab upload success.
        searchboxCallbackRouterRemote.onContextualInputStatusChanged(
            FAKE_TOKEN_STRING,
            ContextUploadStatus.kUploadSuccessful,
            /*error_type=*/ null,
        );
        await searchboxCallbackRouterRemote.$.flushForTesting();

        await composebox.updateComplete;
        await microtasksFinished();

        const submitContainer: HTMLElement|null =
            getSubmitContainer(composebox);
        assertTrue(!!submitContainer, 'Submit container button should exist');
        assertFalse(
            submitButton?.disabled, 'Submit button should not be disabled');

        assertStyle(
            submitButton, 'pointer-events', 'auto',
            'Submit button should not be disabled');
        assertStyle(
            submitContainer, 'cursor', 'pointer',
            'Submit button cursor should be pointer');
        assertTrue(!!submitContainer, 'Submit container button should exist');

        submitContainer?.click();

        // Flush the macrotask queue / event loop
        await new Promise(resolve => setTimeout(resolve, 0));
        await composebox.updateComplete;
        await microtasksFinished();

        assertEquals(0, composebox.attachedContext.size);

        // Should be no longer `EXPANDING` after successful upload and submit
        // click.
        assertNotEquals(
            composebox.animationState, GlowAnimationState.EXPANDING);
      });



  interface ToolModeInfo {
    toolMode: ToolMode;
    text: string;
  }

  const toolModes: ToolModeInfo[] = [
    {
      toolMode: ToolMode.kDeepSearch,
      text: 'Deep Search',
    },
    {
      toolMode: ToolMode.kImageGen,
      text: 'Create Images',
    },
    {
      toolMode: ToolMode.kCanvas,
      text: 'Canvas',
    },
  ];
  for (const toolModeInfo of toolModes) {
    test(toolModeInfo.text + ': thread change resets input', async () => {
      await setActiveTool(toolModeInfo.toolMode);

      await composebox.updateComplete;
      await microtasksFinished();

      let toolChip =
          composebox.shadowRoot.querySelector('cr-composebox-tool-chip');

      assertTrue(!!toolChip, toolModeInfo.text + ' chip should be present');

      callbackRouterRemote.onZeroStateChange(/*isZeroState=*/ true);
      await callbackRouterRemote.$.flushForTesting();

      await composebox.updateComplete;
      await microtasksFinished();

      toolChip = composebox.shadowRoot.querySelector('cr-composebox-tool-chip');
      assertFalse(!!composebox.input, 'Input value should be cleared');
      assertTrue(
          composebox.fileUploadsComplete, 'File uploads should be complete');
      assertFalse(!!composebox.result, 'Autocomplete result should be cleared');
    });
  }
});

suite('ContextualTasksComposeboxZeroStateTest PlaceholderHints', () => {
  installComposeboxZeroStateTestHooks();

  test('Multiple files updates zero state placeholder', async () => {
    const contextualComposebox = contextualTasksApp.$.composebox;
    const innerComposebox = contextualComposebox.$.composebox;

    const token1 = {high: 0n, low: 1n} as unknown as UnguessableToken;
    const token2 = {high: 0n, low: 2n} as unknown as UnguessableToken;
    innerComposebox.addFileContextForTesting({
      type: 'image/png',
      uuid: token1,
      status: ContextUploadStatus.kUploadSuccessful,
    } as ComposeboxFile);
    innerComposebox.addFileContextForTesting({
      type: 'application/pdf',
      uuid: token2,
      status: ContextUploadStatus.kUploadSuccessful,
    } as ComposeboxFile);
    await contextualComposebox.updateComplete;
    await innerComposebox.updateComplete;

    assertEquals(
        'Ask about these',
        innerComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#input')!.getAttribute(
                'placeholder'));
  });

  test('Single tab file updates zero state placeholder', async () => {
    const contextualComposebox = contextualTasksApp.$.composebox;
    const innerComposebox = contextualComposebox.$.composebox;

    const token = {high: 0n, low: 1n} as unknown as UnguessableToken;
    innerComposebox.addFileContextForTesting({
      type: 'tab',
      uuid: token,
      status: ContextUploadStatus.kUploadSuccessful,
    } as ComposeboxFile);
    await contextualComposebox.updateComplete;
    await innerComposebox.updateComplete;

    assertEquals(
        'Ask about this tab',
        innerComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#input')!.getAttribute(
                'placeholder'));
  });

  test('Single image file updates zero state placeholder', async () => {
    const contextualComposebox = contextualTasksApp.$.composebox;
    const innerComposebox = contextualComposebox.$.composebox;

    const token = {high: 0n, low: 1n} as unknown as UnguessableToken;
    innerComposebox.addFileContextForTesting({
      type: 'image/png',
      uuid: token,
      status: ContextUploadStatus.kUploadSuccessful,
    } as ComposeboxFile);
    await contextualComposebox.updateComplete;
    await innerComposebox.updateComplete;

    assertEquals(
        'Ask about this image',
        innerComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#input')!.getAttribute(
                'placeholder'));
  });

  test('Single pdf file updates zero state placeholder', async () => {
    const contextualComposebox = contextualTasksApp.$.composebox;
    const innerComposebox = contextualComposebox.$.composebox;

    const token = {high: 0n, low: 1n} as unknown as UnguessableToken;
    innerComposebox.addFileContextForTesting({
      type: 'application/pdf',
      uuid: token,
      status: ContextUploadStatus.kUploadSuccessful,
    } as ComposeboxFile);
    await contextualComposebox.updateComplete;
    await innerComposebox.updateComplete;

    assertEquals(
        'Ask about this doc',
        innerComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#input')!.getAttribute(
                'placeholder'));
  });

  test('Single unknown file updates zero state placeholder', async () => {
    const contextualComposebox = contextualTasksApp.$.composebox;
    const innerComposebox = contextualComposebox.$.composebox;

    const token = {high: 0n, low: 1n} as unknown as UnguessableToken;
    innerComposebox.addFileContextForTesting({
      type: 'unknown/type',
      uuid: token,
      status: ContextUploadStatus.kUploadSuccessful,
    } as ComposeboxFile);
    await contextualComposebox.updateComplete;
    await innerComposebox.updateComplete;

    const placeholder =
        innerComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#input')!.getAttribute(
                'placeholder') ||
        '';
    assertFalse(placeholder.includes('Ask about'));
  });

  test('Overlay hint text overridden by file hint', async () => {
    const contextualComposebox = contextualTasksApp.$.composebox;
    const innerComposebox = contextualComposebox.$.composebox;

    // Set overlay hint text to true.
    contextualComposebox.isOverlayOpenForAimVisualSearch = true;

    // Add an image file.
    const token = {high: 0n, low: 1n} as unknown as UnguessableToken;
    innerComposebox.addFileContextForTesting({
      type: 'image/png',
      uuid: token,
      status: ContextUploadStatus.kUploadSuccessful,
    } as ComposeboxFile);

    await contextualComposebox.updateComplete;
    await innerComposebox.updateComplete;

    // File hint should take precedence over overlay hint.
    assertEquals(
        'Ask about this image',
        innerComposebox.getInputElement()
            .shadowRoot.querySelector<HTMLElement>('#input')!.getAttribute(
                'placeholder'));
  });
});

suite('ContextualTasksComposeboxZeroStateTest KeyboardAndLoading', () => {
  installComposeboxZeroStateTestHooks();

  test('Arrow in zero state is ignored in full tab', async () => {
    callbackRouterRemote.onZeroStateChange(true);
    testHandler.setIsShownInTab(true);

    callbackRouterRemote.onSidePanelStateChanged();
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    const event = new KeyboardEvent('keydown', {
      key: 'ArrowDown',
      cancelable: true,
      bubbles: true,
      composed: true,
    });

    composebox.dispatchEvent(event);
    await microtasksFinished();

    // DropdownNeeded by default is supposed to be false, so arrow
    // keys should be ignored.
    assertEquals(
        composebox.input, '',
        'Input should not change since arrow down does not select suggestion');
    assertEquals(
        composebox.selectedMatchIndex, -1,
        'No suggestion should be selected on arrow down in zero state full tab');
    const event2 = new KeyboardEvent('keydown', {
      key: 'ArrowUp',
      cancelable: true,
      bubbles: true,
      composed: true,
    });

    composebox.dispatchEvent(event2);
    await microtasksFinished();

    assertEquals(
        composebox.input, '',
        'Input should not change since arrow up does not select suggestion');
    assertEquals(
        composebox.selectedMatchIndex, -1,
        'No suggestion should be selected on arrow up in zero state full tab');
  });

  test('Arrow in zero state is ignored in side panel', async () => {
    callbackRouterRemote.onZeroStateChange(true);
    testHandler.setIsShownInTab(false);  // side panel

    callbackRouterRemote.onSidePanelStateChanged();
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    const event = new KeyboardEvent('keydown', {
      key: 'ArrowDown',
      cancelable: true,
      bubbles: true,
      composed: true,
    });

    composebox.dispatchEvent(event);
    await microtasksFinished();

    // DropdownNeeded by default is supposed to be false, so arrow
    // keys should be ignored.
    assertEquals(
        composebox.input, '',
        'Input should not change since arrow down does not select suggestion');
    assertEquals(
        composebox.selectedMatchIndex, -1,
        'No suggestion should be selected on arrow down in zero state full tab');
    const event2 = new KeyboardEvent('keydown', {
      key: 'ArrowUp',
      cancelable: true,
      bubbles: true,
      composed: true,
    });

    composebox.dispatchEvent(event2);
    await microtasksFinished();

    assertEquals(
        composebox.input, '',
        'Input should not change since arrow up does not select suggestion');
    assertEquals(
        composebox.selectedMatchIndex, -1,
        'No suggestion should be selected on arrow up in zero state full tab');
  });

  test('clicking activity link calls navigateUrl', async () => {
    loadTimeData.overrideValues({
      suggestionActivityLink:
          'Learn more about <a href="https://google.com/">activity</a>',
    });

    callbackRouterRemote.onZeroStateChange(true);
    callbackRouterRemote.onSidePanelStateChanged();

    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    const contextualComposebox = contextualTasksApp.$.composebox;
    // Manual trigger since it depends on results.
    contextualComposebox.$.composebox.dispatchEvent(
        new CustomEvent('show-suggestion-activity-link', {detail: true}));
    await contextualComposebox.updateComplete;

    const activityLink =
        contextualComposebox.shadowRoot.querySelector('localized-link');
    assertTrue(!!activityLink, 'Activity link should be present');

    const anchor = activityLink.shadowRoot.querySelector('a');
    assertTrue(!!anchor, 'Anchor tag should be present');

    anchor.click();
    await microtasksFinished();

    const url = await mockComposeboxPageHandler.whenCalled('navigateUrl');
    assertEquals('https://google.com/', url);
  });

  test(
      'composebox and header are hidden until frame finishes loading',
      async () => {
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const appElement = document.createElement('contextual-tasks-app');
        document.body.appendChild(appElement);
        await appElement.updateComplete;
        await microtasksFinished();

        // Verify initial state has is-dom-content-loaded_ and elements are
        // hidden
        assertFalse(appElement.hasAttribute('is-dom-content-loaded_'));
        const composebox = appElement.$.composebox;
        const headerWrapper = appElement.$.composeboxHeaderWrapper;

        assertEquals('hidden', window.getComputedStyle(composebox).visibility);
        assertEquals('none', window.getComputedStyle(composebox).pointerEvents);
        assertEquals(
            'hidden', window.getComputedStyle(headerWrapper).visibility);
        assertEquals(
            'none', window.getComputedStyle(headerWrapper).pointerEvents);

        // Simulate content loading finished
        window.dispatchEvent(new MessageEvent('message', {
          data: 'domContentLoaded',
        }));
        await appElement.updateComplete;
        await microtasksFinished();

        // Verify the attribute is added and elements are no longer hidden
        assertTrue(appElement.hasAttribute('is-dom-content-loaded_'));
        assertEquals('visible', window.getComputedStyle(composebox).visibility);
      });
});

suite('ContextualTasksComposeboxZeroStateTest', () => {
  installComposeboxZeroStateTestHooks();

  suite('NextboxAnimationLimiting', () => {
    setup(() => {
      loadTimeData.overrideValues({
        contextMenuAnimationLimitingEnabled: true,
      });
      mockComposeboxPageHandler.setResultFor(
          'canShowNextboxAnimation', Promise.resolve({canShow: true}));
    });

    test('allow animation if canShow is true', async () => {
      contextualTasksApp.$.composebox.isZeroState = true;
      await microtasksFinished();

      assertEquals(
          1, mockComposeboxPageHandler.getCallCount('canShowNextboxAnimation'));
      assertEquals(
          1,
          mockComposeboxPageHandler.getCallCount(
              'recordNextboxAnimationImpression'));
      const [shown] =
          mockComposeboxPageHandler.getArgs('recordNextboxAnimationImpression');
      assertTrue(shown);
    });

    test('block animation if canShow is false', async () => {
      mockComposeboxPageHandler.setResultFor(
          'canShowNextboxAnimation', Promise.resolve({canShow: false}));
      contextualTasksApp.$.composebox.isZeroState = true;
      await microtasksFinished();

      assertEquals(
          1, mockComposeboxPageHandler.getCallCount('canShowNextboxAnimation'));
      assertEquals(
          1,
          mockComposeboxPageHandler.getCallCount(
              'recordNextboxAnimationImpression'));
      const [shown] =
          mockComposeboxPageHandler.getArgs('recordNextboxAnimationImpression');
      assertFalse(shown);
    });

    test('allow animation if limiting is disabled', async () => {
      loadTimeData.overrideValues({
        contextMenuAnimationLimitingEnabled: false,
      });
      contextualTasksApp.$.composebox.isZeroState = true;
      await microtasksFinished();

      assertEquals(
          0, mockComposeboxPageHandler.getCallCount('canShowNextboxAnimation'));
      assertEquals(
          1,
          mockComposeboxPageHandler.getCallCount(
              'recordNextboxAnimationImpression'));
      const [shown] =
          mockComposeboxPageHandler.getArgs('recordNextboxAnimationImpression');
      assertTrue(shown);
    });
  });
});
