// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://context-hub/app.js';

import type {ContextHubAppElement} from 'chrome://context-hub/app.js';
import {browserProxyFactory, PageHandlerRemote} from 'chrome://context-hub/context_hub.mojom-webui.js';
import {browserProxyFactory as launchpadBrowserProxyFactory, PageHandlerRemote as LaunchpadPageHandlerRemote} from 'chrome://context-hub/launchpad.mojom-webui.js';
import type {CrMenuSelectorElement} from 'chrome://resources/cr_elements/cr_menu_selector/cr_menu_selector.js';
import type {CrToggleElement} from 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('ContextHubApp', () => {
  let handler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let launchpadHandler: TestMock<LaunchpadPageHandlerRemote>&
      LaunchpadPageHandlerRemote;
  let app: ContextHubAppElement;

  function resetUrlAndStorage() {
    window.history.replaceState(
        null, '', window.location.pathname + window.location.search);
    localStorage.clear();
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    resetUrlAndStorage();
    loadTimeData.overrideValues({
      kLaunchpad: false,
      kProjectResume: false,
      kGeneralFeedbackFormUrl: '',
    });
    handler = TestMock.fromClass(PageHandlerRemote);
    handler.setResultFor(
        'getAllMemoryBankEntries', Promise.resolve({entries: []}));
    handler.setResultFor(
        'getMemoryBankChatHistory', Promise.resolve({history: []}));
    handler.setResultFor('getProjectResume', Promise.resolve({
      result: {
        cards: [],
        lastUpdatedTime: {internalValue: 0n},
        hasError: false,
      },
    }));
    const {instance} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);

    launchpadHandler = TestMock.fromClass(LaunchpadPageHandlerRemote);
    launchpadHandler.setResultFor('getTasks', Promise.resolve({
      tasks: [],
      metadata: {
        isGenerating: false,
        lastGenerationTime: null,
        hasError: false,
      },
    }));
    launchpadHandler.setResultFor(
        'getTaskFeedbacks', Promise.resolve({feedbacks: []}));
    const {instance: launchpadInstance} =
        launchpadBrowserProxyFactory.createForTest(launchpadHandler);
    launchpadBrowserProxyFactory.setInstance(launchpadInstance);
  });

  teardown(() => {
    resetUrlAndStorage();
  });

  async function createApp() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    app = document.createElement('context-hub-app');
    document.body.appendChild(app);
    await microtasksFinished();
  }

  function getSelector(): CrMenuSelectorElement {
    return app.shadowRoot.querySelector<CrMenuSelectorElement>('#selector')!;
  }

  test(
      'hides launchpad and defaults to memory-banks when disabled',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: false});
        await createApp();

        assertNull(app.shadowRoot.querySelector('a[data-route="launchpad"]'));
        assertEquals('memory-banks', getSelector().selected);
        assertTrue(!!app.shadowRoot.querySelector('memory-banks'));
        assertNull(app.shadowRoot.querySelector('ai-taskbox'));
        assertNull(app.shadowRoot.querySelector('#giveFeedbackButton'));
        assertNull(app.shadowRoot.querySelector('#feedbackModeToggle'));
      });

  test('falls back to memory-banks when launchpad is disabled', async () => {
    loadTimeData.overrideValues({kLaunchpad: false});

    window.location.hash = '#launchpad';
    await createApp();
    assertEquals('memory-banks', getSelector().selected);
    assertTrue(!!app.shadowRoot.querySelector('memory-banks'));
    assertNull(app.shadowRoot.querySelector('ai-taskbox'));

    window.location.hash = '#ai-taskbox';
    await createApp();
    assertEquals('memory-banks', getSelector().selected);
    assertTrue(!!app.shadowRoot.querySelector('memory-banks'));
    assertNull(app.shadowRoot.querySelector('ai-taskbox'));

    resetUrlAndStorage();
    localStorage.setItem('context_hub_current_view', 'launchpad');
    await createApp();
    assertEquals('memory-banks', getSelector().selected);
    assertTrue(!!app.shadowRoot.querySelector('memory-banks'));
    assertNull(app.shadowRoot.querySelector('ai-taskbox'));
  });

  test('defaults to launchpad when enabled after disabled visit', async () => {
    loadTimeData.overrideValues({kLaunchpad: false});
    await createApp();
    assertEquals('memory-banks', getSelector().selected);
    assertNull(localStorage.getItem('context_hub_current_view'));
    assertEquals('', window.location.hash);

    loadTimeData.overrideValues({kLaunchpad: true});
    await createApp();
    assertTrue(!!app.shadowRoot.querySelector('a[data-route="launchpad"]'));
    assertEquals('launchpad', getSelector().selected);
    assertTrue(!!app.shadowRoot.querySelector('ai-taskbox'));
    assertNull(app.shadowRoot.querySelector('memory-banks'));
  });

  test(
      'shows launchpad and defaults to it when kLaunchpad is enabled',
      async () => {
        loadTimeData.overrideValues({kLaunchpad: true});
        await createApp();

        assertTrue(!!app.shadowRoot.querySelector('a[data-route="launchpad"]'));
        assertEquals('launchpad', getSelector().selected);
        assertTrue(!!app.shadowRoot.querySelector('ai-taskbox'));
        assertNull(app.shadowRoot.querySelector('memory-banks'));
        assertEquals(1, launchpadHandler.getCallCount('getTasks'));
      });

  test('renders record-replay side panel when side_panel=1', async () => {
    const originalUrl = window.location.href;
    const hadRecordReplay = loadTimeData.valueExists('kRecordReplay');
    const previousRecordReplay =
        hadRecordReplay ? loadTimeData.getBoolean('kRecordReplay') : false;
    loadTimeData.overrideValues({kRecordReplay: true});
    handler.setResultFor('getSkillRecordingState', Promise.resolve({
      state: {
        isRecording: false,
        actions: [],
        transcripts: [],
        compiledPromptPreview: '',
      },
    }));
    const sidePanelUrl = new URL(originalUrl);
    sidePanelUrl.searchParams.set('side_panel', '1');
    sidePanelUrl.hash = '#memory-banks';
    window.history.replaceState(null, '', sidePanelUrl.toString());
    try {
      await createApp();

      assertNull(app.shadowRoot.querySelector('.webui-header'));
      assertNull(app.shadowRoot.querySelector('aside'));
      const contentArea = app.shadowRoot.querySelector('.content-area');
      assertTrue(!!contentArea);
      assertTrue(contentArea.classList.contains('side-panel'));
      assertTrue(!!app.shadowRoot.querySelector('record-replay-side-panel'));
      assertNull(app.shadowRoot.querySelector('record-replay'));

      // Hash changes are ignored in side panel mode.
      window.location.hash = '#topics';
      window.dispatchEvent(new HashChangeEvent('hashchange'));
      await microtasksFinished();
      assertTrue(!!app.shadowRoot.querySelector('record-replay-side-panel'));
      assertNull(app.shadowRoot.querySelector('topics-view'));
    } finally {
      window.history.replaceState(null, '', originalUrl);
      loadTimeData.overrideValues({kRecordReplay: previousRecordReplay});
    }
  });

  test('shows and routes to project-resume only when enabled', async () => {
    loadTimeData.overrideValues({kProjectResume: false});
    window.location.hash = '#project-resume';
    await createApp();
    assertNull(app.shadowRoot.querySelector('a[data-route="project-resume"]'));
    assertEquals('memory-banks', getSelector().selected);
    assertNull(app.shadowRoot.querySelector('project-resume'));

    resetUrlAndStorage();
    localStorage.setItem('context_hub_current_view', 'project-resume');
    await createApp();
    assertEquals('memory-banks', getSelector().selected);
    assertNull(app.shadowRoot.querySelector('project-resume'));

    loadTimeData.overrideValues({kProjectResume: true});
    await createApp();
    const items = Array.from(app.shadowRoot.querySelectorAll<HTMLAnchorElement>(
        '#selector a[role="menuitem"]'));
    assertTrue(items.length > 0);
    assertEquals(
        'project-resume', items[items.length - 1]!.getAttribute('data-route'));
    assertEquals('project-resume', getSelector().selected);
    assertTrue(!!app.shadowRoot.querySelector('project-resume'));

    resetUrlAndStorage();
    window.location.hash = '#project-resume';
    await createApp();
    assertEquals('project-resume', getSelector().selected);
    assertTrue(!!app.shadowRoot.querySelector('project-resume'));
  });

  test(
      'shows header feedback controls only on launchpad and syncs toggle',
      async () => {
        loadTimeData.overrideValues({
          kLaunchpad: true,
          kGeneralFeedbackFormUrl: '  https://forms.example.com/feedback  ',
        });
        await createApp();

        assertTrue(!!app.shadowRoot.querySelector('.webui-header'));
        assertTrue(!!app.shadowRoot.querySelector('#giveFeedbackButton'));
        const toggle = app.shadowRoot.querySelector<CrToggleElement>(
            '#feedbackModeToggle');
        assertTrue(!!toggle);
        assertTrue(toggle.checked);

        const taskbox = app.shadowRoot.querySelector('ai-taskbox');
        assertTrue(!!taskbox);
        assertTrue(taskbox.feedbackModeEnabled);

        const openedUrls: Array<[string|URL|undefined, string|undefined]> = [];
        const origOpen = window.open;
        window.open = ((url?: string|URL, target?: string) => {
          openedUrls.push([url, target]);
          return null;
        }) as typeof window.open;
        try {
          app.shadowRoot.querySelector<HTMLElement>(
              '#giveFeedbackButton')!.click();
        } finally {
          window.open = origOpen;
        }
        assertEquals(1, openedUrls.length);
        assertEquals('https://forms.example.com/feedback', openedUrls[0]![0]);
        assertEquals('_blank', openedUrls[0]![1]);

        toggle.click();
        await microtasksFinished();
        assertFalse(toggle.checked);
        assertFalse(taskbox.feedbackModeEnabled);
        assertNull(app.shadowRoot.querySelector('#giveFeedbackButton'));

        window.location.hash = '#memory-banks';
        window.dispatchEvent(new HashChangeEvent('hashchange'));
        await microtasksFinished();
        assertNull(app.shadowRoot.querySelector('#giveFeedbackButton'));
        assertNull(app.shadowRoot.querySelector('#feedbackModeToggle'));

        window.location.hash = '#launchpad';
        window.dispatchEvent(new HashChangeEvent('hashchange'));
        await microtasksFinished();
        const remountedToggle = app.shadowRoot.querySelector<CrToggleElement>(
            '#feedbackModeToggle');
        assertTrue(!!remountedToggle);
        assertFalse(remountedToggle.checked);
        assertNull(app.shadowRoot.querySelector('#giveFeedbackButton'));
        assertFalse(
            app.shadowRoot.querySelector('ai-taskbox')!.feedbackModeEnabled);
      });

  test(
      'hides giveFeedbackButton when kGeneralFeedbackFormUrl is empty or invalid',
      async () => {
        for (const url of ['', '   ', 'javascript:alert(1)']) {
          loadTimeData.overrideValues({
            kLaunchpad: true,
            kGeneralFeedbackFormUrl: url,
          });
          await createApp();

          assertNull(app.shadowRoot.querySelector('#giveFeedbackButton'));
          assertTrue(!!app.shadowRoot.querySelector('#feedbackModeToggle'));
        }
      });
});
