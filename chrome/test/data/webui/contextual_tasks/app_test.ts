// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://contextual-tasks/app.js';

import {ToolbarBrowserProxyImpl} from 'chrome://contextual-tasks/contextual_tasks_toolbar_browser_proxy.js';
import {PostMessageHandler} from 'chrome://contextual-tasks/post_message_handler.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {assertStyle, createContextualTasksAppElement, fixtureUrl, setupTestHandler, simulateLoadCommit} from './contextual_tasks_test_utils.js';
import {TestToolbarBrowserProxy} from './test_contextual_tasks_browser_proxy.js';

// clang-format off
// <if expr="not is_android">
import type {ContextualTasksInfoTooltipElement} from 'chrome://contextual-tasks/info_tooltip.js';
import type {ContextualTasksOnboardingTooltipElement} from 'chrome://contextual-tasks/onboarding_tooltip.js';
// </if>
// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
import {PageHandlerRemote as ComposeboxPageHandlerRemote} from 'chrome://resources/cr_components/composebox/composebox.mojom-webui.js';
import {ComposeboxProxyImpl} from 'chrome://resources/cr_components/composebox/composebox_proxy.js';
import {PageCallbackRouter as SearchboxPageCallbackRouter, PageHandlerRemote as SearchboxPageHandlerRemote} from 'chrome://resources/mojo/components/omnibox/browser/searchbox.mojom-webui.js';
import type {InputState} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
import {ModelMode, ToolMode} from 'chrome://resources/mojo/components/omnibox/composebox/composebox_query.mojom-webui.js';
// </if>
// clang-format on

function createBeforeRequestDetails(url: string):
    chrome.webRequest.OnBeforeRequestDetails {
  return {
    requestId: '1',
    url,
    method: 'GET',
    frameId: 0,
    parentFrameId: -1,
    tabId: 0,
    type: 'main_frame' as chrome.webRequest.ResourceType,
    timeStamp: 0,
  };
}

// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
// Detach the threadFrame load listeners and remove the element so real
// <webview> events cannot race manual event simulation or Mojo updates.
async function removeThreadFrameToPreventRaceConditions() {
  const appElement = document.querySelector('contextual-tasks-app');
  appElement?.removeThreadFrameListenersForTesting();
  const threadFrame = appElement?.$.threadFrame;

  if (threadFrame && isVisible(threadFrame)) {
    threadFrame.remove();
    await microtasksFinished();
  }
}
// </if> not is_android or enable_webui_contextual_tasks_composebox

// Captured before any test calls window.history.replaceState().
const initialUrl = window.location.href;
// Captured before any test overrides chrome_host.
const initialChromeHost = loadTimeData.valueExists('chrome_host') ?
    loadTimeData.getString('chrome_host') :
    '';
let metrics: MetricsTracker;

// The tests are split into small suites so that each browser test stays within
// the test launcher timeout. Every suite calls this to share the setup.
function addCommonSetup() {
  setup(() => {
    Object.defineProperty(window.navigator, 'onLine', {
      get: () => true,
      configurable: true,
    });

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    if (initialUrl) {
      window.history.replaceState({}, '', initialUrl);
    }
    loadTimeData.overrideValues({
      chrome_host: initialChromeHost,
      enableBasicModeZOrder: true,
      enableComposeboxJumpFix: false,
      isGhostLoaderVisible: false,
      isAiPage: true,
      windowTrackingEnabled: true,
      nlmUrlParam: 'ajid',
      enableCustomNlmUi: true,
      composeboxSmartTabSharingVisible: false,
      isAimEligible: true,
      isZeroState: false,
      isZeroStateKnownOnInit: true,
      contextManagementInComposeboxEnabled: false,
      askGCoBrowseEnabled: true,
      isAskGTooltipDismissCountBelowCap: true,
      askGTooltipSessionImpressionCap: 10,
    });
    metrics = fakeMetricsPrivate();
    setupTestHandler('http://example.com');
    ToolbarBrowserProxyImpl.setInstance(new TestToolbarBrowserProxy());

    // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
    const mockComposeboxPageHandler =
        TestMock.fromClass(ComposeboxPageHandlerRemote);
    mockComposeboxPageHandler.setResultFor(
        'canShowNextboxAnimation', Promise.resolve({canShow: true}));
    const mockSearchboxPageHandler =
        TestMock.fromClass(SearchboxPageHandlerRemote);
    mockSearchboxPageHandler.setResultFor(
        'getPageClassification',
        Promise.resolve({metricSource: 'CO_BROWSING_COMPOSEBOX'}));
    // Construct a plain InputState here because this file also runs on
    // Android, where MockInputState (searchbox_test_utils.ts) is not built.
    const defaultInputState: InputState = {
      allowedModels: [],
      allowedTools: [],
      allowedInputTypes: [],
      activeModel: ModelMode.kUnspecified,
      activeTool: ToolMode.kUnspecified,
      disabledModels: [],
      disabledTools: [],
      disabledInputTypes: [],
      toolConfigs: [],
      modelConfigs: [],
      inputTypeConfigs: [],
      toolsSectionConfig: null,
      modelSectionConfig: null,
      hintText: '',
      maxInputsByType: {},
      maxTotalInputs: 0,
      willFulfillInAim: true,
    };
    mockSearchboxPageHandler.setResultFor(
        'getInputState', Promise.resolve({state: defaultInputState}));
    const searchboxCallbackRouter = new SearchboxPageCallbackRouter();
    ComposeboxProxyImpl.setInstance(new ComposeboxProxyImpl(
        mockComposeboxPageHandler, mockSearchboxPageHandler,
        searchboxCallbackRouter));
    // </if>
  });

  teardown(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });
}

suite('ContextualTasksAppTest', function() {
  addCommonSetup();

  test('gets thread url', async () => {
    const {handler} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    assertEquals(1, handler.getCallCount('getThreadUrl'));
  });

  test('gets task url when query param set and updates title', async () => {
    // Set a task Uuid as a query parameter.
    const taskId = '123';
    window.history.replaceState({}, '', `?chrome_task_id=${taskId}`);

    // Set the q query parameter for the AI page.
    const query = 'abc';
    const fixtureUrlWithQuery = `${fixtureUrl}?q=${query}`;
    const {handler, callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrlWithQuery);

    assertDeepEquals(
        {value: taskId}, await handler.whenCalled('getUrlForTask'));
    assertDeepEquals({value: taskId}, await handler.whenCalled('setTaskId'));
    assertEquals(query, await handler.whenCalled('setThreadTitle'));

    callbackRouterRemote.setThreadTitle(query);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(document.title, query);
  });

  test('sets title to default string when query param is not set', async () => {
    // Set a task Uuid as a query parameter.
    const taskId = '123';
    window.history.replaceState({}, '', `?chrome_task_id=${taskId}`);

    // Don't set the q query parameter for the AI page.
    const {handler, callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    assertDeepEquals(
        {value: taskId}, await handler.whenCalled('getUrlForTask'));
    assertDeepEquals({value: taskId}, await handler.whenCalled('setTaskId'));
    assertEquals('', await handler.whenCalled('setThreadTitle'));

    callbackRouterRemote.setThreadTitle('');
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals('AI Mode', document.title);
  });

  test('properties initialized from loadTimeData', async () => {
    loadTimeData.overrideValues({
      isAiPage: false,
      isZeroState: false,
    });

    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    assertFalse(appElement.hasAttribute('is-ai-page_'));
    assertFalse(appElement.hasAttribute('is-zero-state_'));
  });

  test(
      'host initialized from loadTimeData and URL parameter is ignored',
      async () => {
        const urlParamHost = 'untrusted.host.com';
        const loadTimeDataHost = 'trusted.host.com';
        window.history.replaceState({}, '', `?chrome_host=${urlParamHost}`);
        loadTimeData.overrideValues({chrome_host: loadTimeDataHost});

        const appElement = document.createElement('contextual-tasks-app');
        document.body.appendChild(appElement);
        await microtasksFinished();

        const response = appElement.onBeforeRequestForTesting(
            createBeforeRequestDetails('https://example.com/'));
        assertTrue(!!response.redirectUrl);
        assertEquals(loadTimeDataHost, new URL(response.redirectUrl).host);
      });


  test('restores thread if task param set', async () => {
    window.history.replaceState({}, '', '?chrome_task_id=123');

    // Don't set the q query parameter for the AI page.
    const {handler} =
        await createContextualTasksAppElement(/*url=*/ 'http://example.com');

    assertEquals(1, handler.getCallCount('getUrlForTask'));
  });

  test('does not attempt to restore thread if params available', async () => {
    window.history.replaceState(
        {}, '', '?chrome_task_id=123&thread=333&turn=444&title=wrong');

    const threadId = '111';
    const turnId = '222';
    const title = 'title';
    const {appElement} = await createContextualTasksAppElement(
        /*url=*/ `http://example.com?mtid=${threadId}&mstk=${turnId}&q=${
            title}`);

    const threadUrl = new URL(appElement.getThreadUrlForTesting());

    assertEquals(threadId, threadUrl.searchParams.get('mtid'));
    assertEquals(turnId, threadUrl.searchParams.get('mstk'));
    assertEquals(title, threadUrl.searchParams.get('q'));
  });
});

suite('ContextualTasksAppHistoryTest', function() {
  addCommonSetup();

  test('history entry added if task changes', async () => {
    window.history.replaceState(
        {}, '', '?chrome_task_id=111&thread=222&turn=333&title=wrong');

    const {callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const initialHistoryLength = window.history.length;

    // Since the task ID is different from the one above, this call should add
    // an entry to history.
    callbackRouterRemote.setTaskDetails({value: '123'}, fixtureUrl, false);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(initialHistoryLength + 1, window.history.length);
  });

  test('no history entry added if task did not change', async () => {
    window.history.replaceState(
        {}, '', '?chrome_task_id=111&thread=222&turn=333&title=wrong');

    const {callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const initialHistoryLength = window.history.length;

    // Since the task ID is is the same as above, a history entry should not be
    // added.
    callbackRouterRemote.setTaskDetails({value: '111'}, fixtureUrl, true);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(initialHistoryLength, window.history.length);
  });

  test('resetForNewThread resets frame src and updates task id', async () => {
    const {appElement, handler, callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const newTaskId = {value: 'new-task-uuid-456'};
    const newThreadUrl = 'http://example.com/new_thread?aep=1';

    callbackRouterRemote.resetForNewThread(newTaskId, newThreadUrl);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(
        'http://example.com/new_thread?aep=1', appElement.$.threadFrame.src);
    assertDeepEquals(newTaskId, await handler.whenCalled('setTaskId'));
  });

  test('back navigation fetches previous task url', async () => {
    window.history.replaceState(
        {}, '', '?chrome_task_id=111&thread=222&turn=333&title=wrong');

    const {appElement, handler, callbackRouterRemote} =
        await createContextualTasksAppElement(
            /*url=*/ 'http://example.com?mtid=111&mstk=222&q=title');
    const {promise, resolve} = Promise.withResolvers<void>();
    appElement.setPopStateFinishedCallbackForTesting(resolve);
    await microtasksFinished();

    // Fake a task change event.
    callbackRouterRemote.setTaskDetails(
        {value: '999'}, 'http://example.com?mtid=111&mstk=222&q=title', false);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    window.history.back();

    // There should have been a call to get the url for the previous task.
    assertDeepEquals({value: '111'}, await handler.whenCalled('getUrlForTask'));

    await promise;
  });

  test('history requested if url param set', async () => {
    // Make sure the history panel is requested in the URL.
    window.history.replaceState({}, '', '?open_history=true');

    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ 'http://example.com');

    const threadUrl = new URL(appElement.getThreadUrlForTesting());

    // The param to open history should have been added to the initial thread
    // URL.
    assertEquals('1', threadUrl.searchParams.get('atvm'));

    // The URL param asking to open history should have been removed.
    const currentUrl = new URL(window.location.href);
    assertFalse(currentUrl.searchParams.has('open_history'));

    await microtasksFinished();
  });
});

suite('ContextualTasksAppPageStateTest', function() {
  addCommonSetup();

  test('error page shown if pending error page is true for task', async () => {
    const taskId = '123';
    window.history.replaceState({}, '', `?chrome_task_id=${taskId}`);

    const {appElement} = await createContextualTasksAppElement(
        /*url=*/ 'http://example.com',
        /*setupHandler=*/
        (h) => {
          h.setIsPendingErrorPage({value: taskId}, true);
        },
        /*waitForInitialLoadStart=*/ false);

    assertTrue(appElement.hasAttribute('is-error-page-visible_'));
  });

  test(
      'error page not shown if pending error page is not true for task',
      async () => {
        const {appElement} = await createContextualTasksAppElement(
            /*url=*/ 'http://example.com');

        assertFalse(appElement.hasAttribute('is-error-page-visible_'));
      });

  // Regression test for crbug.com/481763884. The error dialog is only added to
  // the DOM once it is needed, so showing it must not rely on the dialog
  // already being present.
  test('oauth error dialog is shown when requested', async () => {
    const {appElement, callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    assertFalse(!!appElement.shadowRoot.querySelector(
        'contextual-tasks-error-dialog'));

    callbackRouterRemote.showOauthErrorDialog();
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    const errorDialog =
        appElement.shadowRoot.querySelector('contextual-tasks-error-dialog');
    assertTrue(!!errorDialog);
    await microtasksFinished();
    assertTrue(errorDialog.$.dialog.open);
  });

  test('toolbar visibility changes for tab and side panel', async () => {
    const {appElement, handler, callbackRouterRemote} =
        await createContextualTasksAppElement(
            /*url=*/ fixtureUrl,
            /*setupHandler=*/ (h) => {
              h.setIsShownInTab(true);
            });

    assertFalse(!!appElement.shadowRoot.querySelector('top-toolbar'));

    // Now fake an event where the UI is moved to a side panel.
    handler.setIsShownInTab(false);

    callbackRouterRemote.onSidePanelStateChanged();
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertTrue(!!appElement.shadowRoot.querySelector('top-toolbar'));
  });

  test('thread url set immediately', async () => {
    const {handler} = setupTestHandler(fixtureUrl);

    const app = document.createElement('contextual-tasks-app');
    document.body.appendChild(app);

    await handler.whenCalled('getThreadUrl');
    await microtasksFinished();

    const webview = app.shadowRoot.querySelector('webview');
    assertTrue(!!webview);
    const src = webview.getAttribute('src');
    assertTrue(!!src);
    assertTrue(src.startsWith(fixtureUrl));
  });

  test('task details updated in url', async () => {
    // Set the q query parameter for the AI page.
    const query = 'abc';
    const fixtureUrlWithQuery = `${fixtureUrl}?q=${query}`;
    const {callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrlWithQuery);

    const taskId = {value: '12345'};
    callbackRouterRemote.setTaskDetails(taskId, fixtureUrlWithQuery, true);
    await callbackRouterRemote.$.flushForTesting();

    const currentUrl = new URL(window.location.href);
    assertEquals(taskId.value, currentUrl.searchParams.get('chrome_task_id'));
  });

  test('aim url updates webui url params', async () => {
    const {callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const taskId = {value: '12345'};
    const aimUrl = `${fixtureUrl}/search?q=123&mtid=456&old_param=1`;
    callbackRouterRemote.setTaskDetails(taskId, aimUrl, true);
    await callbackRouterRemote.$.flushForTesting();

    let currentUrl = new URL(window.location.href);
    assertEquals('123', currentUrl.searchParams.get('q'));
    assertEquals('456', currentUrl.searchParams.get('mtid'));
    assertEquals('1', currentUrl.searchParams.get('old_param'));
    assertEquals('12345', currentUrl.searchParams.get('chrome_task_id'));

    // Ensure old params are removed if no longer present on the aim URL.
    const updatedAimUrl = `${fixtureUrl}/search?q=123&mtid=456&new_param=2`;
    callbackRouterRemote.setTaskDetails(taskId, updatedAimUrl, true);
    await callbackRouterRemote.$.flushForTesting();

    currentUrl = new URL(window.location.href);
    assertEquals('123', currentUrl.searchParams.get('q'));
    assertEquals('456', currentUrl.searchParams.get('mtid'));
    assertEquals('2', currentUrl.searchParams.get('new_param'));
    assertFalse(currentUrl.searchParams.has('old_param'));
    assertEquals('12345', currentUrl.searchParams.get('chrome_task_id'));
  });

  test('aim url updates webui url fragment', async () => {
    const {callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const taskId = {value: '12345'};
    const aimUrl = `${fixtureUrl}/search?q=123#my-fragment`;
    callbackRouterRemote.setTaskDetails(taskId, aimUrl, true);
    await callbackRouterRemote.$.flushForTesting();

    let currentUrl = new URL(window.location.href);
    assertEquals('123', currentUrl.searchParams.get('q'));
    assertEquals('#my-fragment', currentUrl.hash);

    // Ensure fragment is removed if no longer present on the aim URL.
    const updatedAimUrl = `${fixtureUrl}/search?q=123`;
    callbackRouterRemote.setTaskDetails(taskId, updatedAimUrl, true);
    await callbackRouterRemote.$.flushForTesting();

    currentUrl = new URL(window.location.href);
    assertEquals('', currentUrl.hash);
  });

  // Disabled: crbug.com/507859340
  test.skip('cs param updates dark mode only on commit', async () => {
    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);
    // Initial state should be light mode (or whatever default is).
    assertFalse(appElement.getDarkModeForTesting());
    const urlWithCs1 = `${fixtureUrl}?cs=1`;
    // 1. Test that loadstart alone does NOT update theme.
    const eventStart = {
      url: urlWithCs1,
      isTopLevel: true,
    } as unknown as chrome.webviewTag.LoadStartEvent;
    appElement.onThreadFrameLoadStartForTesting(eventStart);
    await microtasksFinished();
    // Should still be false because logic moved to
    // maybeOnThreadFrameTopLevelNavigation which is called on commit/redirect.
    assertFalse(appElement.getDarkModeForTesting());
    // 2. Test that loadabort prevents update.
    const eventAbort = {
      url: urlWithCs1,
      isTopLevel: true,
    } as unknown as chrome.webviewTag.LoadAbortEvent;
    await appElement.onThreadFrameLoadAbortForTesting(eventAbort);
    await microtasksFinished();
    assertFalse(appElement.getDarkModeForTesting());
    // 3. Test that loadcommit updates theme.
    // Need to call loadstart again to set lastThreadFrameLoadStartEvent_
    appElement.onThreadFrameLoadStartForTesting(eventStart);
    await microtasksFinished();
    const eventCommit = {
      url: urlWithCs1,
      isTopLevel: true,
    } as unknown as chrome.webviewTag.LoadCommitEvent;
    appElement.onThreadFrameLoadCommitForTesting(eventCommit);
    await microtasksFinished();
    assertTrue(appElement.getDarkModeForTesting());
  });
});

suite('ContextualTasksAppToolbarTest', function() {
  addCommonSetup();

  // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
  test('isAiPage reflected in dom', async () => {
    // Wait for the initial load start so its isAiPage_ update can't overwrite
    // the status sent below.
    const {appElement, toolbarProxy} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    assertFalse(appElement.hasAttribute('is-ai-page_'));

    toolbarProxy.callbackRouterRemote.onAiPageStatusChanged(false);
    await toolbarProxy.callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    await appElement.updateComplete;

    assertFalse(appElement.hasAttribute('is-ai-page_'));

    toolbarProxy.callbackRouterRemote.onAiPageStatusChanged(true);
    await toolbarProxy.callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    await appElement.updateComplete;

    assertTrue(appElement.hasAttribute('is-ai-page_'));
  });

  test('dark mode updates toolbar button icon color token', async () => {
    const {appElement} = await createContextualTasksAppElement(
        /*url=*/ fixtureUrl,
        /*setupHandler=*/ undefined,
        /*waitForInitialLoadStart=*/ false);

    appElement.toggleAttribute('dark-mode_', true);
    await appElement.updateComplete;

    const iconColor = getComputedStyle(appElement)
                          .getPropertyValue('--toolbar-button-icon-color')
                          .replace(/\s+/g, '');
    assertEquals('rgba(199,199,199,1)', iconColor);
  });
  // </if> not is_android or enable_webui_contextual_tasks_composebox

  // Disabled due to flakiness. See http://crbug.com/481936603.
  test.skip('copies source and aep params on new thread click', async () => {
    const initialThreadUrl = new URL('http://example.com?q=initial');
    initialThreadUrl.searchParams.set('source', 'some-source');
    initialThreadUrl.searchParams.set('aep', 'some-aep');

    const {appElement, handler, callbackRouterRemote} =
        await createContextualTasksAppElement(
            /*url=*/ initialThreadUrl.href,
            /*setupHandler=*/ (h) => {
              h.setIsShownInTab(true);
            });

    // Switch to side panel view, which should show the toolbar.
    handler.setIsShownInTab(false);
    callbackRouterRemote.onSidePanelStateChanged();
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    // Make sure the initial URL is set.
    assertEquals(initialThreadUrl.href, appElement.getThreadUrlForTesting());

    const newThreadUrl = 'http://new-thread.com/';
    handler.setThreadUrl(newThreadUrl);

    // Simulate a new thread click from the toolbar.
    const toolbar = appElement.shadowRoot.querySelector('top-toolbar');
    assertTrue(!!toolbar, 'Toolbar should be visible');
    toolbar.fire('new-thread-click');
    await microtasksFinished();

    const finalUrl = new URL(appElement.getThreadUrlForTesting());
    assertEquals(newThreadUrl, finalUrl.origin + finalUrl.pathname);
    assertEquals('some-source', finalUrl.searchParams.get('source'));
    assertEquals('some-aep', finalUrl.searchParams.get('aep'));
  });

  test(
      'new thread click when threadFrame src is empty does not throw',
      async () => {
        const taskId = '123';
        window.history.replaceState({}, '', `?chrome_task_id=${taskId}`);

        const {appElement, handler} = await createContextualTasksAppElement(
            /*url=*/ `${fixtureUrl}?source=pending-source&aep=pending-aep`,
            /*setupHandler=*/
            (h) => {
              h.setIsShownInTab(false);
              h.setIsPendingErrorPage({value: taskId}, true);
            },
            /*waitForInitialLoadStart=*/ false);
        appElement.removeThreadFrameListenersForTesting();

        const toolbar = appElement.shadowRoot.querySelector('top-toolbar');
        assertTrue(!!toolbar, 'Toolbar should be visible');

        // Because isPendingErrorPage is true, maybeLoadPendingUrl_() has not
        // populated threadFrame.src yet, so it is empty. Also clear pendingUrl_
        // to simulate clicking new thread before initial URL resolution.
        appElement.setPendingUrlForTesting('');
        assertEquals('', appElement.getThreadUrlForTesting());

        const newThreadUrl = `${fixtureUrl}?new_thread=1`;
        handler.setThreadUrl(newThreadUrl);

        toolbar.fire('new-thread-click');
        await microtasksFinished();

        assertEquals(newThreadUrl, appElement.getThreadUrlForTesting());
      });

  test(
      'new thread click keeps thread when browser moves tab to new thread',
      async () => {
        const {appElement, handler} = await createContextualTasksAppElement(
            /*url=*/ fixtureUrl,
            /*setupHandler=*/ (h) => {
              h.setIsShownInTab(false);
            });
        const threadUrl = appElement.getThreadUrlForTesting();
        handler.setMovedToNewThread(true);
        handler.setThreadUrl(`${fixtureUrl}?new_thread=1`);
        handler.resetResolver('getThreadUrl');

        const toolbar = appElement.shadowRoot.querySelector('top-toolbar');
        assertTrue(!!toolbar, 'Toolbar should be visible');
        toolbar.fire('new-thread-click');
        await handler.whenCalled('moveActiveTabToNewThreadIfShared');
        await microtasksFinished();

        // The browser shows the new thread in a new side panel, so this one
        // keeps its thread.
        assertEquals(0, handler.getCallCount('getThreadUrl'));
        assertEquals(threadUrl, appElement.getThreadUrlForTesting());
      });

  test('logs back button metric in full tab', async () => {
    const threadUuid = 'ab12';
    const url = new URL(window.location.href);
    url.searchParams.set('chrome_task_id', threadUuid);
    window.history.pushState({}, '', url.href);

    const {appElement} = await createContextualTasksAppElement(
        /*url=*/ url.href,
        /*setupHandler=*/ (h) => {
          h.setIsShownInTab(true);
        });
    const {promise, resolve} = Promise.withResolvers<void>();
    appElement.setPopStateFinishedCallbackForTesting(resolve);
    await microtasksFinished();

    window.dispatchEvent(new CustomEvent('popstate'));
    await promise;

    // Both recordUserAction and recordBoolean map to the same metric name in
    // the fake metrics tracker.
    assertEquals(
        2,
        metrics.count(
            'ContextualTasks.HistoryNavigation.UserAction.NavigatedInFullTab'));
    assertEquals(
        1,
        metrics.count(
            'ContextualTasks.HistoryNavigation.UserAction.NavigatedInFullTab',
            true));
  });
});

// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
suite('ContextualTasksAppComposeboxBoundsTest', function() {
  addCommonSetup();

  test('sends composebox height update', async () => {
    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    // Mock the post message handler to verify that the composebox height update
    // is sent.
    const mockPostMessageHandler = TestMock.fromClass(PostMessageHandler);
    appElement.setMockPostMessageHandlerForTesting(mockPostMessageHandler);

    // Set the height of the composebox to 123px.
    const composebox =
        appElement.shadowRoot.querySelector('contextual-tasks-composebox');
    assertTrue(!!composebox);
    assertTrue(!!composebox.shadowRoot);
    const innerComposebox = composebox.$.composebox;
    innerComposebox.style.height = '123px';

    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    // Verify that the new composebox height is sent to the webview.
    const sentMessages = mockPostMessageHandler.getArgs('sendObjectMessage');
    assertEquals(1, sentMessages.length);
    assertDeepEquals(
        {type: 'composebox-height-update', height: 123}, sentMessages[0]);
  });

  test(
      'lockInput and unlockInput updates composebox inputEnabled', async () => {
        const {appElement, callbackRouterRemote} =
            await createContextualTasksAppElement(/*url=*/ fixtureUrl);

        const composebox = appElement.$.composebox;
        assertTrue(composebox.inputEnabled);

        callbackRouterRemote.lockInput();
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertFalse(composebox.inputEnabled);

        callbackRouterRemote.unlockInput();
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();

        assertTrue(composebox.inputEnabled);
      });

  test('composebox bounds update styles', async () => {
    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const composebox = appElement.$.composebox;

    const rect = {
      top: 10,
      left: 20,
      width: 100,
      height: 200,
      right: 120,
      bottom: 210,
    };

    // Simulate callback update
    appElement.setForcedComposeboxBoundsForTesting(rect);
    await microtasksFinished();

    const frameRect = appElement.$.threadFrame.getBoundingClientRect();

    // Verify styles applied
    assertEquals('absolute', composebox.style.position);
    assertEquals(
        `${
            (appElement.offsetHeight - (frameRect.top + rect.bottom))
                .toFixed(1)}px`,
        `${parseFloat(composebox.style.bottom).toFixed(1)}px`);
    assertEquals(
        `${(frameRect.left + rect.left).toFixed(1)}px`,
        `${parseFloat(composebox.style.left).toFixed(1)}px`);
    assertEquals(`${rect.width}px`, composebox.style.width);
    assertEquals('', composebox.style.height);

    // Verify zero state clears styles
    appElement.setIsZeroStateForTesting(true);
    await microtasksFinished();

    assertEquals('', composebox.style.position);
    assertEquals('', composebox.style.top);
    assertEquals('', composebox.style.left);
    assertEquals('', composebox.style.width);
    assertEquals('', composebox.style.height);
  });

  test('composebox bounds update styles in nlm', async () => {
    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const composebox = appElement.$.composebox;

    const rect = {
      top: 10,
      left: 20,
      width: 100,
      height: 200,
      right: 120,
      bottom: 210,
    };

    // Simulate callback update
    appElement.setForcedComposeboxBoundsForTesting(rect);
    await microtasksFinished();
    await appElement.updateComplete;

    const frameRect = appElement.$.threadFrame.getBoundingClientRect();

    // Verify styles applied
    assertEquals('absolute', composebox.style.position);

    // Verify zero state clears styles
    appElement.setIsZeroStateForTesting(true);
    await microtasksFinished();
    await appElement.updateComplete;

    assertEquals('', composebox.style.position);

    // Verify inNlm restores styles even in zero state
    appElement.setInNlmForTesting(true);
    await microtasksFinished();
    await appElement.updateComplete;

    // Re-apply forced bounds as they were cleared in zero state.
    appElement.setForcedComposeboxBoundsForTesting(rect);
    await appElement.updateComplete;

    assertEquals('fixed', composebox.style.position);
    assertEquals(
        `${
            (appElement.offsetHeight - (frameRect.top + rect.bottom))
                .toFixed(1)}px`,
        `${parseFloat(composebox.style.bottom).toFixed(1)}px`);
    assertEquals(
        `${(frameRect.left + rect.left).toFixed(1)}px`,
        `${parseFloat(composebox.style.left).toFixed(1)}px`);
    assertEquals(`${rect.width}px`, composebox.style.width);
    assertEquals('', composebox.style.height);
  });
});

suite('ContextualTasksAppComposeboxHiddenTest', function() {
  addCommonSetup();

  test('zero state nullifies and ignores forcedComposeboxBounds', async () => {
    loadTimeData.overrideValues({contextManagementInComposeboxEnabled: false});
    const {appElement, callbackRouterRemote} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    // Simulate loadcommit to set up the target origin in PostMessageHandler.
    const webview = appElement.shadowRoot.querySelector<HTMLElement>('webview');
    assertTrue(!!webview);
    simulateLoadCommit(webview);

    const rect = {
      top: 10,
      left: 20,
      width: 100,
      height: 200,
      right: 120,
      bottom: 210,
    };

    // 1. Set initial bounds.
    appElement.setForcedComposeboxBoundsForTesting(rect);
    assertDeepEquals(rect, appElement.getForcedComposeboxBoundsForTesting());

    // 2. Transition to zero state. Bounds should be nullified.
    callbackRouterRemote.onZeroStateChange(true);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(null, appElement.getForcedComposeboxBoundsForTesting());

    // 3. Try to update bounds while in zero state. They should remain null.
    const message = {
      type: 'input-plate-bounds-update',
      'bounds-rect': rect,
    };
    window.dispatchEvent(new MessageEvent('message', {
      data: message,
      origin: new URL(fixtureUrl).origin,
    }));
    await microtasksFinished();

    assertEquals(null, appElement.getForcedComposeboxBoundsForTesting());

    // 4. Transition out of zero state.
    callbackRouterRemote.onZeroStateChange(false);
    await callbackRouterRemote.$.flushForTesting();
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    // 5. Bounds should now be updatable.
    window.dispatchEvent(new MessageEvent('message', {
      data: message,
      origin: new URL(fixtureUrl).origin,
    }));
    await new Promise(resolve => requestAnimationFrame(resolve));
    await microtasksFinished();

    assertDeepEquals(
        rect.bottom - appElement.$.composebox.offsetHeight,
        appElement.getForcedComposeboxBoundsForTesting()!.top);

    // 6. Transition to NLM mode while in zero state.
    appElement.setInNlmForTesting(true);
    // Explicitly set bounds.
    appElement.setForcedComposeboxBoundsForTesting(rect);
    // Transition to zero state again (to trigger the listener).
    callbackRouterRemote.onZeroStateChange(true);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    // Bounds should NOT be nullified in NLM mode.
    assertDeepEquals(rect, appElement.getForcedComposeboxBoundsForTesting());

    // 7. Bound updates should be accepted in NLM mode even in zero state.
    const newRect = {...rect, top: 100};
    const newMessage = {
      type: 'input-plate-bounds-update',
      'bounds-rect': newRect,
    };
    window.dispatchEvent(new MessageEvent('message', {
      data: newMessage,
      origin: new URL(fixtureUrl).origin,
    }));
    await microtasksFinished();

    assertDeepEquals(
        newRect.bottom - appElement.$.composebox.offsetHeight,
        appElement.getForcedComposeboxBoundsForTesting()!.top);
  });

  test('composebox hidden in nlm when no forced bounds', async () => {
    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    appElement.setIsZeroStateForTesting(false);
    appElement.setInNlmForTesting(true);
    appElement.setIsZeroStateForTesting(false);
    await appElement.updateComplete;
    await microtasksFinished();

    assertTrue(appElement.$.composebox.hidden);

    // Set forced bounds
    const rect = {
      top: 10,
      left: 20,
      width: 100,
      height: 200,
      right: 120,
      bottom: 210,
    };
    appElement.setForcedComposeboxBoundsForTesting(rect);
    await appElement.updateComplete;
    await microtasksFinished();

    assertFalse(appElement.$.composebox.hidden);
  });

  test('composebox hidden when jump fix conditions met', async () => {
    loadTimeData.overrideValues({enableComposeboxJumpFix: true});
    const {appElement, handler, toolbarProxy} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);
    await removeThreadFrameToPreventRaceConditions();

    const composebox = appElement.$.composebox;

    // Initial state setup: AI page, not zero state, no forced bounds
    handler.setIsAiPage(true);
    toolbarProxy.callbackRouterRemote.onAiPageStatusChanged(true);
    appElement.setIsZeroStateForTesting(false);
    appElement.setForcedComposeboxBoundsForTesting(null);
    await toolbarProxy.callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    await appElement.updateComplete;

    assertTrue(composebox.hasAttribute('hidden'));

    // Set forced bounds, composebox should not be hidden
    appElement.setForcedComposeboxBoundsForTesting({
      top: 10, left: 20, width: 100, height: 200, right: 120, bottom: 210,
    });
    await microtasksFinished();
    await appElement.updateComplete;
    assertFalse(composebox.hasAttribute('hidden'));

    // Unset forced bounds, composebox should be hidden again
    appElement.setForcedComposeboxBoundsForTesting(null);
    await microtasksFinished();
    await appElement.updateComplete;
    assertTrue(composebox.hasAttribute('hidden'));

    // Set zero state, composebox should not be hidden
    appElement.setIsZeroStateForTesting(true);
    await microtasksFinished();
    await appElement.updateComplete;
    assertFalse(composebox.hasAttribute('hidden'));

    // Reset zero state, composebox should be hidden
    appElement.setIsZeroStateForTesting(false);
    await microtasksFinished();
    await appElement.updateComplete;
    assertTrue(composebox.hasAttribute('hidden'));

    // Set not AI page, composebox should not be hidden
    toolbarProxy.callbackRouterRemote.onAiPageStatusChanged(false);
    await toolbarProxy.callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    await appElement.updateComplete;
    assertFalse(composebox.hasAttribute('hidden'));
  });

  test('updates clip path on post message', async () => {
    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    // Get the webview element.
    const webview = appElement.shadowRoot.querySelector<HTMLElement>('webview');
    assertTrue(!!webview);

    // Wait for the load handler to finish to avoid a race condition
    // between the post message setting the forcedComposeboxBounds_ and the
    // load commit handler resetting it.

    // Simulate loadcommit to set up the target origin in PostMessageHandler.
    const loadCommitEvent = new Event('loadcommit');
    Object.assign(loadCommitEvent, {isTopLevel: true, url: fixtureUrl});
    webview.dispatchEvent(loadCommitEvent);
    const composebox = appElement.shadowRoot.querySelector<HTMLElement>(
        'contextual-tasks-composebox');
    assertTrue(!!composebox);
    // Simulate an input plate bounds update message.
    // Grab the current dimensions before sending the message
    const currentWidth = composebox.offsetWidth;
    const currentHeight = composebox.offsetHeight;
    const rect = {
      top: 0,
      left: 0,
      width: currentWidth,
      height: currentHeight,
      right: currentWidth,
      bottom: currentHeight,
    };
    const occluder = {
      top: 0,
      left: 0,
      width: 50,
      height: 100,
      right: 50,
      bottom: 100,
    };
    const message = {
      type: 'input-plate-bounds-update',
      'bounds-rect': rect,
      occluders: [occluder],
    };
    window.dispatchEvent(new MessageEvent('message', {
      data: message,
      origin: new URL(fixtureUrl).origin,
    }));
    await microtasksFinished();

    // Verify logic instead of hardcoded values to avoid brittle tests caused by
    // rendering height variations.
    const finalBounds = appElement.getForcedComposeboxBoundsForTesting();
    const actualDomHeight = appElement.$.composebox.offsetHeight;

    // Verify Calculated Properties.
    assertEquals(
        actualDomHeight, finalBounds!.height,
        'The stored height must match the actual DOM offsetHeight at runtime.');
    assertEquals(
        rect.bottom - actualDomHeight, finalBounds!.top,
        'The top coordinate must be correctly calculated as (bottom - actualHeight).');

    // Verify Pass-through Properties.
    assertEquals(
        rect.left, finalBounds!.left,
        'Left should be passed through unchanged.');
    assertEquals(
        rect.width, finalBounds!.width,
        'Width should be passed through unchanged.');
    assertEquals(
        rect.right, finalBounds!.right,
        'Right should be passed through unchanged.');
    assertEquals(
        rect.bottom, finalBounds!.bottom,
        'Bottom should be passed through unchanged.');
    assertDeepEquals([occluder], appElement.getOccludersForTesting());

    // Verify clip-path on webview
    const clipPath = webview.style.clipPath;
    assertTrue(
        clipPath.includes('path'), 'clip-path should contain path');
  });
});
// </if> not is_android or enable_webui_contextual_tasks_composebox

suite('ContextualTasksAppNavigationTest', function() {
  addCommonSetup();

  test('sets isFrameLoading to false when content load finishes', async () => {
    const {appElement} = await createContextualTasksAppElement(
        /*url=*/ fixtureUrl,
        /*setupHandler=*/ undefined,
        /*waitForInitialLoadStart=*/ false);

    // Remove the thread frame and detach listeners to prevent unwanted
    // loadstart/loadcommit events.
    appElement.removeThreadFrameListenersForTesting();
    const threadFrame = appElement.$.threadFrame;
    appElement.shadowRoot.removeChild(threadFrame);
    await microtasksFinished();

    const event = new Event('loadstart');
    Object.assign(event, {url: 'http://example.com', isTopLevel: true});
    appElement.onThreadFrameLoadStartForTesting(
        event as chrome.webviewTag.LoadStartEvent);

    const loadCommitEvent = new Event('loadcommit');
    Object.assign(
        loadCommitEvent, {url: 'http://example.com', isTopLevel: true});
    appElement.onThreadFrameLoadCommitForTesting(
        loadCommitEvent as chrome.webviewTag.LoadCommitEvent);
    await microtasksFinished();

    // Verify isFrameLoading is true.
    // Casting to any to access private property.
    assertTrue(
        appElement.getIsFrameLoadingForTesting(),
        'isFrameLoading should be true');

    // Simulate content load.
    appElement.onThreadFrameContentLoadForTesting();
    await microtasksFinished();

    // Verify isFrameLoading is false.
    assertFalse(
        appElement.getIsFrameLoadingForTesting(),
        'isFrameLoading should be false');
  });

  test('tracks finished top level navigation', async () => {
    setupTestHandler(fixtureUrl);
    const appElement = document.createElement('contextual-tasks-app');
    const event = new Event('loadstart');
    Object.assign(event, {url: fixtureUrl, isTopLevel: true});

    assertFalse(appElement.getHasFinishedTopLevelNavigationForTesting());

    await appElement.onThreadFrameTopLevelNavigationForTesting(event);

    assertTrue(appElement.getHasFinishedTopLevelNavigationForTesting());
    appElement.onThreadFrameContentLoadForTesting();
    assertTrue(appElement.getHasFinishedTopLevelNavigationForTesting());
  });

  test(
      'tracks finished top level navigation when content load wins race',
      async () => {
        const {promise: isAiPagePromise, resolve: resolveIsAiPage} =
            Promise.withResolvers<{isAiPage: boolean}>();
        const {appElement} = await createContextualTasksAppElement(
            /*url=*/ fixtureUrl,
            (handler) => {
              // Keep getThreadUrl pending so the real <webview> does not start
              // navigating before listeners are detached.
              handler.getThreadUrl = () => new Promise(() => {});
              handler.isAiPage = () => isAiPagePromise;
              handler.isZeroState = () => Promise.resolve({isZeroState: false});
            },
            /*waitForInitialLoadStart=*/ false);
        appElement.removeThreadFrameListenersForTesting();
        appElement.shadowRoot.removeChild(appElement.$.threadFrame);
        await microtasksFinished();

        const event = new Event('loadstart');
        Object.assign(event, {url: fixtureUrl, isTopLevel: true});

        assertFalse(appElement.getHasFinishedTopLevelNavigationForTesting());
        assertTrue(appElement.hasAttribute('is-initial-frame-load_'));

        const topLevelNavigationPromise =
            appElement.onThreadFrameTopLevelNavigationForTesting(event);
        assertTrue(appElement.getIsFrameLoadingForTesting());
        appElement.onThreadFrameContentLoadForTesting();
        assertFalse(appElement.getIsFrameLoadingForTesting());
        assertFalse(appElement.getHasFinishedTopLevelNavigationForTesting());
        resolveIsAiPage({isAiPage: true});
        await topLevelNavigationPromise;
        await microtasksFinished();

        assertTrue(appElement.getHasFinishedTopLevelNavigationForTesting());
        assertFalse(appElement.hasAttribute('is-initial-frame-load_'));
      });
});

suite('ContextualTasksAppLoadAbortTest', function() {
  addCommonSetup();

  test('sets isFrameLoading to false when load aborts', async () => {
    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    // Remove the thread frame to prevent unwanted loadstart events.
    appElement.removeThreadFrameListenersForTesting();
    const threadFrame = appElement.$.threadFrame;
    appElement.shadowRoot.removeChild(threadFrame);
    await microtasksFinished();

    const event = new Event('loadstart');
    Object.assign(event, {url: 'http://example.com', isTopLevel: true});
    appElement.onThreadFrameLoadStartForTesting(
        event as chrome.webviewTag.LoadStartEvent);

    // Simulate load abort.
    const loadAbortEvent: chrome.webviewTag.LoadAbortEvent =
        Object.assign(new CustomEvent('loadabort'), {
          isTopLevel: true,
          url: fixtureUrl,
          code: 0,
          reason: 'ERR_CONNECTION_RESET',
        });
    appElement.onThreadFrameLoadAbortForTesting(loadAbortEvent);
    await microtasksFinished();

    // Verify isFrameLoading is false.
    assertFalse(
        appElement.getIsFrameLoadingForTesting(),
        'isFrameLoading should be false');
  });

  test(
      'sets isLoadError true if load abort contains an error document',
      async () => {
        const {appElement} = await createContextualTasksAppElement(
            /*url=*/ fixtureUrl,
            /*setupHandler=*/ (h) => {
              h.isEmbeddedPageErrorDocument = () => {
                return Promise.resolve({isErrorDocument: true});
              };
            });

        // Remove the thread frame to prevent unwanted loadstart events.
        appElement.removeThreadFrameListenersForTesting();
        const threadFrame = appElement.$.threadFrame;
        appElement.shadowRoot.removeChild(threadFrame);
        await microtasksFinished();

        const loadAbortEvent: chrome.webviewTag.LoadAbortEvent =
            Object.assign(new CustomEvent('loadabort'), {
              isTopLevel: true,
              url: fixtureUrl,
              code: 0,
              reason: 'ERR_CONNECTION_RESET',
            });

        // Do NOT await yet.
        const promise =
            appElement.onThreadFrameLoadAbortForTesting(loadAbortEvent);

        await promise;

        // After it resolves it should be true.
        assertTrue(
            appElement.isLoadErrorForTesting,
            'isLoadError_ should be true if it was an error document');
      });

  // <if expr="not is_android or enable_webui_contextual_tasks_composebox">
  test(
      'does not reset forced composebox bounds if navigation aborts',
      async () => {
        setupTestHandler(fixtureUrl);

        const appElement = document.createElement('contextual-tasks-app');
        document.body.appendChild(appElement);
        await microtasksFinished();

        await removeThreadFrameToPreventRaceConditions();

        // Set some initial forced bounds.
        const initialBounds = {
          top: 10, left: 20, width: 100, height: 200, right: 120, bottom: 210,
        };
        appElement.setForcedComposeboxBoundsForTesting(initialBounds);

        // Wait for any composebox height updates to process.
        await appElement.updateComplete;
        await new Promise(resolve => requestAnimationFrame(resolve));
        await microtasksFinished();
        const boundsBeforeNav = appElement.getForcedComposeboxBoundsForTesting();

        // Simulate navigation start.
        const loadStartEvent = new Event('loadstart');
        Object.assign(
            loadStartEvent, {url: 'http://example.com', isTopLevel: true});
        appElement.onThreadFrameLoadStartForTesting(
            loadStartEvent as chrome.webviewTag.LoadStartEvent);
        await microtasksFinished();

        // Bounds should not be reset yet.
        assertDeepEquals(boundsBeforeNav, appElement.getForcedComposeboxBoundsForTesting());

        // Simulate load abort.
        const loadAbortEvent: chrome.webviewTag.LoadAbortEvent =
            Object.assign(new CustomEvent('loadabort'), {
              isTopLevel: true,
              url: 'http://example.com',
              code: 0,
              reason: 'ERR_CONNECTION_RESET',
            });

        const promise =
            appElement.onThreadFrameLoadAbortForTesting(loadAbortEvent);
        await promise;

        // Bounds should still be present.
        assertDeepEquals(boundsBeforeNav, appElement.getForcedComposeboxBoundsForTesting()!);
      });
  // </if> not is_android or enable_webui_contextual_tasks_composebox

  test(
      'leaves isLoadError false if load abort does not contain error document',
      async () => {
        const {handler} = setupTestHandler(fixtureUrl);
        // Override isEmbeddedPageErrorDocument to return false
        handler.isEmbeddedPageErrorDocument = () => {
          return Promise.resolve({isErrorDocument: false});
        };

        const appElement = document.createElement('contextual-tasks-app');
        document.body.appendChild(appElement);
        await microtasksFinished();

        // Remove the thread frame to prevent unwanted loadstart events.
        appElement.removeThreadFrameListenersForTesting();
        const threadFrame = appElement.$.threadFrame;
        appElement.shadowRoot.removeChild(threadFrame);
        await microtasksFinished();

        const loadAbortEvent: chrome.webviewTag.LoadAbortEvent =
            Object.assign(new CustomEvent('loadabort'), {
              isTopLevel: true,
              url: fixtureUrl,
              code: 0,
              reason: 'ERR_ABORTED',
            });

        // Do NOT await yet.
        const promise =
            appElement.onThreadFrameLoadAbortForTesting(loadAbortEvent);

        await promise;

        // After it resolves it should be false.
        assertFalse(
            appElement.isLoadErrorForTesting,
            'isLoadError_ should be false if it was not an error document');
      });

  test('addCommonSearchParams overrides parameters except cs', async () => {
    const {handler} = setupTestHandler(fixtureUrl);
    handler.getCommonSearchParams = () => {
      return Promise.resolve({
        params: {
          'cs': '1',
          'hl': 'en',
          'gsc': '2',
        },
      });
    };

    const appElement = document.createElement('contextual-tasks-app');
    document.body.appendChild(appElement);
    await microtasksFinished();

    let response = appElement.onBeforeRequestForTesting(
        createBeforeRequestDetails('https://example.com'));
    assertTrue(!!response.redirectUrl);
    let url = new URL(response.redirectUrl);
    assertEquals('1', url.searchParams.get('cs'));
    assertEquals('en', url.searchParams.get('hl'));
    assertEquals('2', url.searchParams.get('gsc'));

    response = appElement.onBeforeRequestForTesting(createBeforeRequestDetails(
        'https://example.com?hl=override_hl&gsc=override_gsc'));
    assertTrue(!!response.redirectUrl);
    url = new URL(response.redirectUrl);
    assertEquals('1', url.searchParams.get('cs'));
    assertEquals('override_hl', url.searchParams.get('hl'));
    assertEquals('override_gsc', url.searchParams.get('gsc'));

    response = appElement.onBeforeRequestForTesting(
        createBeforeRequestDetails('https://example.com?cs=0&hl=another'));
    assertTrue(!!response.redirectUrl);
    url = new URL(response.redirectUrl);
    assertEquals('1', url.searchParams.get('cs'));
    assertEquals('another', url.searchParams.get('hl'));
  });
});

// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
suite('ContextualTasksAppComposeboxHeaderTest', function() {
  addCommonSetup();

  test('composebox hidden when isAimEligible is false', async () => {
    loadTimeData.overrideValues({
      isAimEligible: false,
      isZeroState: true,
    });

    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    assertTrue(appElement.$.composebox.hidden);
  });

  test('composebox header wrapper hidden when isAimEligible is false', async () => {
    loadTimeData.overrideValues({
      isAimEligible: false,
      isZeroState: true,
    });

    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const wrapper = appElement.$.composeboxHeaderWrapper;
    assertTrue(wrapper.hasAttribute('hidden'));
  });

  test('composebox header wrapper hidden when isZeroState is false', async () => {
    const {appElement} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    appElement.setIsZeroStateForTesting(false);
    await microtasksFinished();
    await appElement.updateComplete;

    const wrapper = appElement.$.composeboxHeaderWrapper;
    assertStyle(wrapper, 'display', 'none');
  });

  test(
      'composebox header wrapper hidden when isInputHidden is true',
      async () => {
        const {appElement, callbackRouterRemote} =
            await createContextualTasksAppElement(/*url=*/ fixtureUrl);

        // Initial state
        appElement.setIsZeroStateForTesting(false);
        await microtasksFinished();
        await appElement.updateComplete;
        const wrapper = appElement.$.composeboxHeaderWrapper;
        assertFalse(wrapper.hasAttribute('hidden'));

        callbackRouterRemote.hideInput();
        await callbackRouterRemote.$.flushForTesting();
        await microtasksFinished();
        await appElement.updateComplete;

        assertTrue(wrapper.hasAttribute('hidden'));
      });
});
// </if> not is_android or enable_webui_contextual_tasks_composebox

// <if expr="not is_android or enable_webui_contextual_tasks_composebox">
suite('ContextualTasksAppZeroStateTest', function() {
  addCommonSetup();

  test('side panel zero state plays animations immediately', async () => {
    loadTimeData.overrideValues({isZeroState: true});
    const {appElement} = await createContextualTasksAppElement(
        /*url=*/ fixtureUrl,
        (h) => {
          h.isShownInTab = () => Promise.resolve({isInTab: false});
          h.setIsZeroState(true);
        },
        /*waitForInitialLoadStart=*/ false);
    appElement.removeThreadFrameListenersForTesting();

    await appElement.updateComplete;
    await microtasksFinished();

    assertTrue(appElement.classList.contains('play-zero-state'));
    assertTrue(appElement.$.composebox.classList.contains('play-zero-state'));
  });

  test(
      'side panel zero state is visible before DOM content loads', async () => {
        const {appElement, callbackRouterRemote} =
            await createContextualTasksAppElement(
                /*url=*/ fixtureUrl,
                (h) => {
                  h.isShownInTab = () => Promise.resolve({isInTab: false});
                },
                /*waitForInitialLoadStart=*/ false);
        appElement.removeThreadFrameListenersForTesting();

        callbackRouterRemote.onZeroStateChange(true);
        await callbackRouterRemote.$.flushForTesting();
        await appElement.updateComplete;
        await microtasksFinished();

        assertFalse(appElement.$.composebox.hidden);
        assertStyle(appElement.$.composebox, 'visibility', 'visible');

        const wrapper = appElement.$.composeboxHeaderWrapper;
        assertFalse(wrapper.hasAttribute('hidden'));
        assertStyle(wrapper, 'visibility', 'visible');
      });

  test('composebox stays hidden until zero state is known', async () => {
    loadTimeData.overrideValues({isZeroStateKnownOnInit: false});
    const {promise: isZeroStatePromise, resolve: resolveIsZeroState} =
        Promise.withResolvers<{isZeroState: boolean}>();
    const {appElement} = await createContextualTasksAppElement(
        /*url=*/ fixtureUrl,
        (h) => {
          h.isShownInTab = () => Promise.resolve({isInTab: false});
          h.isAiPage = () => Promise.resolve({isAiPage: true});
          h.isZeroState = () => isZeroStatePromise;
        },
        /*waitForInitialLoadStart=*/ false);
    appElement.removeThreadFrameListenersForTesting();

    await appElement.updateComplete;
    await microtasksFinished();

    // The browser hasn't said whether this is the zero state yet, so the
    // composebox must not be shown in either state.
    assertTrue(appElement.$.composebox.hidden);
    assertTrue(appElement.$.composeboxHeaderWrapper.hasAttribute('hidden'));
    assertFalse(appElement.hasAttribute('is-zero-state_'));

    resolveIsZeroState({isZeroState: true});
    await microtasksFinished();
    await appElement.updateComplete;
    await microtasksFinished();

    assertTrue(appElement.hasAttribute('is-zero-state_'));
    assertFalse(appElement.$.composebox.hidden);
    assertFalse(appElement.$.composeboxHeaderWrapper.hasAttribute('hidden'));
  });

  test('composebox is shown on load when zero state is known', async () => {
    loadTimeData.overrideValues(
        {isZeroStateKnownOnInit: true, isZeroState: false});
    const {appElement} = await createContextualTasksAppElement(
        /*url=*/ fixtureUrl,
        (h) => {
          h.isShownInTab = () => Promise.resolve({isInTab: false});
          // Never resolves, so only the load time value is used.
          h.isZeroState = () => new Promise(() => {});
        },
        /*waitForInitialLoadStart=*/ false);
    appElement.removeThreadFrameListenersForTesting();

    await appElement.updateComplete;
    await microtasksFinished();

    assertFalse(appElement.$.composebox.hidden);
    assertFalse(appElement.hasAttribute('is-zero-state_'));
  });

  test('side panel navigation to zero state plays animations', async () => {
    const {appElement, handler} = await createContextualTasksAppElement(
        /*url=*/ fixtureUrl, (h) => {
          h.isShownInTab = () => Promise.resolve({isInTab: false});
          h.isZeroState = () => Promise.resolve({isZeroState: false});
          h.isAiPage = () => Promise.resolve({isAiPage: true});
        });

    await appElement.updateComplete;
    await microtasksFinished();

    assertFalse(appElement.classList.contains('play-zero-state'));
    assertFalse(appElement.$.composebox.classList.contains('play-zero-state'));

    const url = 'chrome://contextual-tasks/zero-state';
    handler.isZeroState = (testUrl) => {
      return Promise.resolve({isZeroState: testUrl === url});
    };
    handler.isAiPage = (testUrl) => {
      return Promise.resolve({isAiPage: testUrl === url});
    };

    const {promise, resolve} = Promise.withResolvers<void>();
    appElement.setOnLoadStartFinishedCallbackForTesting(resolve);

    const threadFrame = appElement.$.threadFrame;

    const loadStartEvent = new Event('loadstart');
    Object.assign(loadStartEvent, {isTopLevel: true, url: url});
    threadFrame.dispatchEvent(loadStartEvent);

    const loadCommitEvent = new Event('loadcommit');
    Object.assign(loadCommitEvent, {isTopLevel: true, url: url});
    threadFrame.dispatchEvent(loadCommitEvent);

    await promise;
    await appElement.updateComplete;
    await microtasksFinished();

    assertTrue(appElement.classList.contains('play-zero-state'));
    assertTrue(appElement.$.composebox.classList.contains('play-zero-state'));
  });
});
// </if> not is_android or enable_webui_contextual_tasks_composebox

// <if expr="not is_android">
suite('ContextualTasksAppTooltipTest', function() {
  addCommonSetup();

  test('askGTooltipDismissed calls browser proxy', async () => {
    const {appElement, handler} =
        await createContextualTasksAppElement(/*url=*/ fixtureUrl);

    const askGTooltip =
        appElement.shadowRoot.querySelector('#askGTooltip');
    assertTrue(!!askGTooltip);

    askGTooltip.dispatchEvent(new CustomEvent('tooltip-dismissed'));

    await handler.whenCalled('askGTooltipDismissed');
  });

  suite('TooltipVisibility', () => {
    setup(() => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;

      loadTimeData.overrideValues({
        showOnboardingTooltip: true,
        isOnboardingTooltipDismissCountBelowCap: true,
        webUIOmniboxAskGAboutThisPageEnabled: true,
        isAskGTooltipDismissCountBelowCap: true,
        askGTooltipSessionImpressionCap: 10,
        askGCoBrowseEnabled: true,
      });
    });

    async function createTooltipTestApp(
        entryPoint: string, isShownInTab: boolean) {
      loadTimeData.overrideValues({entryPoint});

      const {appElement} = await createContextualTasksAppElement(
          /*url=*/ fixtureUrl,
          (handler) => {
            handler.setIsShownInTab(isShownInTab);
          },
          /*waitForInitialLoadStart=*/ false);
      appElement.removeThreadFrameListenersForTesting();

      // Return the same anchor elements on every call, like the real
      // composebox. `updated()` recomputes `askGTooltipTarget_` on every
      // render, so a new element per call re-renders the app forever.
      const contextEntrypointElement = document.createElement(
          'cr-composebox-contextual-entrypoint-and-menu');
      const automaticActiveTabChipElement = document.createElement('div');
      const crComposebox = appElement.$.composebox.getComposebox();
      crComposebox.getContextEntrypointElement = () => contextEntrypointElement;
      crComposebox.getAutomaticActiveTabChipElement = () =>
          automaticActiveTabChipElement;
      crComposebox.getHasAutomaticActiveTabChipToken = () => true;
      return appElement;
    }

    test('AskG shows when eligible', async () => {
      const appElement = await createTooltipTestApp(
          /*entryPoint=*/ 'omnibox_action', /*isShownInTab=*/ false);

      appElement.updateTooltipVisibilityForTesting();
      await microtasksFinished();

      const askGTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksInfoTooltipElement>('#askGTooltip');
      assertTrue(!!askGTooltip);
      assertTrue(askGTooltip.target !== null);

      const onboardingTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksOnboardingTooltipElement>(
                  '#onboardingTooltip');
      assertTrue(!!onboardingTooltip);
      assertFalse(onboardingTooltip.shouldShow);
    });

    test('AskG shows when eligible for omnibox popup button', async () => {
      const appElement = await createTooltipTestApp(
          /*entryPoint=*/ 'omnibox_popup_button', /*isShownInTab=*/ false);

      appElement.updateTooltipVisibilityForTesting();
      await microtasksFinished();

      const askGTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksInfoTooltipElement>('#askGTooltip');
      assertTrue(!!askGTooltip);
      assertTrue(askGTooltip.target !== null);

      const onboardingTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksOnboardingTooltipElement>(
                  '#onboardingTooltip');
      assertTrue(!!onboardingTooltip);
      assertFalse(onboardingTooltip.shouldShow);
    });

    test('AskG shows when eligible in tab mode', async () => {
      const appElement = await createTooltipTestApp(
          /*entryPoint=*/ 'omnibox_tab_search', /*isShownInTab=*/ true);

      appElement.updateTooltipVisibilityForTesting();
      await microtasksFinished();

      const askGTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksInfoTooltipElement>('#askGTooltip');
      assertTrue(!!askGTooltip);
      assertTrue(askGTooltip.target !== null);

      const onboardingTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksOnboardingTooltipElement>(
                  '#onboardingTooltip');
      assertTrue(!!onboardingTooltip);
      assertFalse(onboardingTooltip.shouldShow);
    });

    test(
        'AskG does not show in tab mode for ineligible entry point',
        async () => {
          const appElement = await createTooltipTestApp(
              /*entryPoint=*/ 'omnibox_action', /*isShownInTab=*/ true);

          appElement.updateTooltipVisibilityForTesting();
          await microtasksFinished();

          const askGTooltip =
              appElement.shadowRoot
                  .querySelector<ContextualTasksInfoTooltipElement>(
                      '#askGTooltip');
          assertTrue(!!askGTooltip);
          assertEquals(null, askGTooltip.target);
        });

    test('AskG does not show when feature disabled', async () => {
      loadTimeData.overrideValues({
        webUIOmniboxAskGAboutThisPageEnabled: false,
      });
      const appElement = await createTooltipTestApp(
          /*entryPoint=*/ 'omnibox_action', /*isShownInTab=*/ false);

      appElement.updateTooltipVisibilityForTesting();
      await microtasksFinished();

      const askGTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksInfoTooltipElement>('#askGTooltip');
      assertTrue(!!askGTooltip);
      assertEquals(null, askGTooltip.target);
    });

    test('AskG does not show when ineligible entry point', async () => {
      const appElement = await createTooltipTestApp(
          /*entryPoint=*/ 'toolbar', /*isShownInTab=*/ false);

      appElement.updateTooltipVisibilityForTesting();
      await microtasksFinished();

      const askGTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksInfoTooltipElement>('#askGTooltip');
      assertTrue(!!askGTooltip);
      assertEquals(null, askGTooltip.target);
    });

    test('Onboarding is not suppressed when AskG is not eligible', async () => {
      const appElement = await createTooltipTestApp(
          /*entryPoint=*/ 'toolbar', /*isShownInTab=*/ false);

      appElement.updateTooltipVisibilityForTesting();
      await microtasksFinished();

      const onboardingTooltip =
          appElement.shadowRoot
              .querySelector<ContextualTasksOnboardingTooltipElement>(
                  '#onboardingTooltip');
      assertTrue(!!onboardingTooltip);
      assertTrue(onboardingTooltip.shouldShow);
    });
  });
});
// </if>
