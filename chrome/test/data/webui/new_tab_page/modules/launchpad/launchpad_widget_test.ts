// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {CrButtonElement, DisableModuleEvent, LaunchpadAction, LaunchpadPageRemote, LaunchpadSourceReference, LaunchpadTask, LaunchpadTasksGenerationMetadata, LaunchpadWidgetElement} from 'chrome://new-tab-page/lazy_load.js';
import {launchpadDescriptor, LaunchpadPageHandlerRemote, launchpadProxyFactory, LaunchpadTaskStatus, LaunchpadUserAction, MAX_URLS_TO_OPEN_IN_TAB_GROUP, ModuleRegistry} from 'chrome://new-tab-page/lazy_load.js';
import type {CrA11yAnnouncerMessagesSentEvent} from 'chrome://new-tab-page/new_tab_page.js';
import {getAnnouncerInstance, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertLT, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

const FIXED_NOW_MS = Date.UTC(2026, 11, 4, 12, 0, 0);
const INITIAL_LOAD_SHIMMER_DELAY_MS = 400;
const RELATIVE_TIME_UPDATE_INTERVAL_MS = 60_000;

function createMojoTime(timestampMs: number) {
  return {
    internalValue: BigInt(timestampMs) * 1000n + 11644473600000000n,
  };
}

function createMetadata(
    overrides: Partial<LaunchpadTasksGenerationMetadata> = {}):
    LaunchpadTasksGenerationMetadata {
  return {
    isGenerating: false,
    lastGenerationTime: null,
    hasError: false,
    ...overrides,
  };
}

function createGmailRef(
    messageUrl: string, subject = 'Mail'): LaunchpadSourceReference {
  return {
    gmail: {
      messageUrl,
      subject,
    },
  };
}

function createHistoryRef(
    url: string, title = 'Page'): LaunchpadSourceReference {
  return {
    chromeHistoryEntry: {
      url,
      title,
      visitTimestamp: {internalValue: 0n},
    },
  };
}

function createHumanAction(
    targetUrl: string, label = 'Open link'): LaunchpadAction {
  return {
    label,
    payload: {
      humanAction: {targetUrl},
    },
  };
}

function createViewReferencesAction(
    references: LaunchpadSourceReference[], label = ''): LaunchpadAction {
  return {
    label,
    payload: {
      viewReferencesAction: {references},
    },
  };
}

function createBrowserTaskAction(
    targetUrl: string, actionPrompt: string,
    label = 'Check-in'): LaunchpadAction {
  return {
    label,
    payload: {
      browserTaskAction: {targetUrl, actionPrompt},
    },
  };
}

function createTask(overrides: Partial<LaunchpadTask> = {}): LaunchpadTask {
  return {
    id: '1',
    title: 'Default Task',
    description: 'Default Description',
    status: LaunchpadTaskStatus.kActive,
    score: 0.5,
    sourceReferences: [],
    actions: [createHumanAction('https://example.com/action', 'Open')],
    deadlineLabel: '',
    ...overrides,
  };
}

suite('NewTabPageModulesLaunchpadWidgetTest', () => {
  let callbackRemote: LaunchpadPageRemote;
  let handler: TestMock<LaunchpadPageHandlerRemote>&LaunchpadPageHandlerRemote;
  let windowProxy: TestMock<WindowProxy>;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    document.body.style.setProperty('--cr-animations-disabled', '1');
    loadTimeData.overrideValues({
      launchpadBugReportUrl: '',
      launchpadCanActOnWeb: false,
      launchpadFeedbackUrl: '',
      userGivenName: '',
    });
    windowProxy = installMock(WindowProxy);
    windowProxy.setResultFor('now', 0);
    windowProxy.setResultFor('currentTimeMs', FIXED_NOW_MS);
    windowProxy.setResultFor('matchMedia', {matches: false});
    let nextTimerId = 1;
    windowProxy.setResultMapperFor('setTimeout', () => nextTimerId++);
    handler = TestMock.fromClass(LaunchpadPageHandlerRemote);
    handler.setResultFor(
        'getTasks', Promise.resolve({tasks: [], metadata: createMetadata()}));
    handler.setResultFor('generateTasks', Promise.resolve({success: true}));
    handler.setResultFor(
        'openUrlsInTabGroup', Promise.resolve({success: true}));
    handler.setResultFor('runTask', Promise.resolve({success: true}));
    handler.setResultFor('updateTaskStatus', Promise.resolve({success: true}));
    const {instance, remote} = launchpadProxyFactory.createForTest(handler);
    callbackRemote = remote;
    launchpadProxyFactory.setInstance(instance);
    // TODO(crbug.com/592754522): Stub ariaNotify() so force-accessibility
    // Linux builds (ATK < 2.50) do not hit a DCHECK in AXTree when layout
    // changes occur between announcements.
    getAnnouncerInstance().$.messages.ariaNotify = () => {};
  });

  async function createLaunchpadWidget(): Promise<LaunchpadWidgetElement> {
    const module =
        await launchpadDescriptor.initialize(0) as LaunchpadWidgetElement;
    assertTrue(!!module);
    windowProxy.resetResolver('setTimeout');
    windowProxy.resetResolver('clearTimeout');
    document.body.append(module);
    await microtasksFinished();
    return module;
  }

  async function pushTasks(tasks: LaunchpadTask[]) {
    callbackRemote.onTasksChanged(tasks);
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
  }

  async function pushMetadata(
      overrides: Partial<LaunchpadTasksGenerationMetadata> = {}) {
    callbackRemote.onTasksGenerationStateChanged(createMetadata(overrides));
    await callbackRemote.$.flushForTesting();
    await microtasksFinished();
  }

  function findTimeoutCall(durationMs: number): [() => void, number]|undefined {
    const calls =
        windowProxy.getArgs('setTimeout') as Array<[() => void, number]>;
    return calls.findLast(([, duration]) => duration === durationMs);
  }

  function normalizeText(element: HTMLElement): string {
    return element.textContent.replace(/\s+/g, ' ').trim();
  }

  function listenForAnnouncement(): Promise<CrA11yAnnouncerMessagesSentEvent> {
    return eventToPromise('cr-a11y-announcer-messages-sent', document.body);
  }

  async function assertAnnounced(
      announcement: Promise<CrA11yAnnouncerMessagesSentEvent>,
      expectedMessages: string[]) {
    const event = await announcement;
    assertDeepEquals(expectedMessages, event.detail.messages);
  }

  test('shows zero state greeting and empty card by default', async () => {
    const module = await createLaunchpadWidget();

    assertEquals(1, handler.getCallCount('getTasks'));
    assertTrue(isVisible(module.$.moduleHeader));
    assertEquals(
        loadTimeData.getString('modulesLaunchpadTitle'),
        module.$.moduleHeader.headerText);
    assertTrue(isVisible(module.$.headerActions));
    assertTrue(isVisible(module.$.refreshButton));
    assertEquals('Refresh to-dos', module.$.refreshButton.title);
    assertEquals(
        'Refresh to-dos', module.$.refreshButton.getAttribute('aria-label'));
    assertFalse(isVisible(module.$.refreshingStatus));
    assertFalse(isVisible(module.$.updatedText));
    assertFalse(isVisible(module.$.errorStatus));

    assertFalse(isVisible(module.$.greetingRow));
    assertFalse(isVisible(module.$.greeting));
    assertTrue(isVisible(module.$.emptyStateCard));
    assertEquals(
        'modules:cookie',
        module.$.emptyStateCard.querySelector('#emptyStateIconBackground')
            ?.getAttribute('icon'));
    assertEquals(
        'cr:check',
        module.$.emptyStateCard.querySelector('#emptyStateIcon')
            ?.getAttribute('icon'));
    assertEquals(
        'You’re caught up on your top to-dos',
        normalizeText(module.$.emptyStateTitle));
    assertEquals(
        'Check for more to-dos on the full page',
        normalizeText(module.$.emptyStateDescription));
    assertTrue(isVisible(module.$.emptyStateSeeMoreButton));
    assertEquals('See more', normalizeText(module.$.emptyStateSeeMoreButton));
    assertTrue(isVisible(module.$.seeMore));
    assertTrue(isVisible(module.$.seeMoreLink));
    assertEquals('Open full page', normalizeText(module.$.seeMoreLink));
    assertEquals(
        'Open full page for Chrome Launchpad to-dos',
        module.$.seeMoreLink.getAttribute('aria-label'));
    assertEquals('chrome://context-hub/#launchpad', module.$.seeMoreLink.href);
    assertFalse(isVisible(module.$.generatingCard));
    assertFalse(isVisible(module.$.taskList));

    const emptySeeMoreUsageFired = eventToPromise('usage', module);
    module.$.emptyStateSeeMoreButton.click();
    await emptySeeMoreUsageFired;
    assertEquals(
        'chrome://context-hub/#launchpad',
        await windowProxy.whenCalled('open'));

    // Populated or blank userGivenName keeps greeting hidden in zero state.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({userGivenName: '  Camille  '});
    const namedModule = await createLaunchpadWidget();
    assertFalse(isVisible(namedModule.$.greetingRow));
    assertFalse(isVisible(namedModule.$.greeting));

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({userGivenName: '   '});
    const blankNameModule = await createLaunchpadWidget();
    assertFalse(isVisible(blankNameModule.$.greetingRow));
    assertFalse(isVisible(blankNameModule.$.greeting));
  });

  test(
      'renders task cards, populated greeting, and see more link', async () => {
        loadTimeData.overrideValues({launchpadCanActOnWeb: true});
        const singleTask: LaunchpadTask[] = [
          createTask({
            id: '1',
            title: 'Check in for your flight from LAX-OGG',
            description:
                'Qatar Airways QR 572, confirmation ABJE48, passport required',
            score: 0.9,
            actions: [createBrowserTaskAction(
                'https://example.com/checkin', 'Check in for flight QR 572',
                'Check-in')],
          }),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: singleTask,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();

        assertTrue(isVisible(module.$.greeting));
        assertEquals(
            'You have 1 to-do to focus on', normalizeText(module.$.greeting));
        assertFalse(isVisible(module.$.emptyStateCard));
        assertTrue(isVisible(module.$.taskList));
        assertTrue(isVisible(module.$.seeMore));
        assertEquals(
            'chrome://context-hub/#launchpad', module.$.seeMoreLink.href);
        assertEquals('_blank', module.$.seeMoreLink.target);
        assertEquals('noopener', module.$.seeMoreLink.rel);
        assertEquals('See all', normalizeText(module.$.seeMoreLink));
        assertEquals(
            'See all Chrome Launchpad to-dos',
            module.$.seeMoreLink.getAttribute('aria-label'));

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({
          launchpadCanActOnWeb: true,
          userGivenName: 'Camille',
        });
        const tasks: LaunchpadTask[] = [
          ...singleTask,
          createTask({
            id: '2',
            title: 'RSVP to Maya\'s birthday party',
            description: 'Saturday, June 7 at 6 PM',
            score: 0.8,
            actions: [createBrowserTaskAction(
                'https://example.com/rsvp', 'RSVP to Maya birthday party',
                'RSVP')],
          }),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const namedModule = await createLaunchpadWidget();

        assertTrue(isVisible(namedModule.$.greeting));
        assertEquals(
            'Hi Camille 👋 You have 2 to-dos to focus on',
            normalizeText(namedModule.$.greeting));
        assertFalse(isVisible(namedModule.$.emptyStateCard));
        assertTrue(isVisible(namedModule.$.taskList));

        const items = namedModule.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item');
        assertEquals(tasks.length, items.length);

        const expectedLabels = ['Check-in', 'RSVP'];
        for (let i = 0; i < tasks.length; i++) {
          const item = items[i]!;
          const expected = tasks[i]!;
          assertTrue(isVisible(item.$.completeButton));
          assertEquals('Mark complete', item.$.completeButton.title);
          assertEquals(
              `Mark ${expected.title} as complete`,
              item.$.completeButton.getAttribute('aria-label'));
          assertEquals(expected.title, item.$.title.textContent.trim());
          assertEquals(
              expected.description, item.$.description.textContent.trim());

          const autoBrowseButton =
              item.shadowRoot.querySelector<HTMLElement>('#autoBrowseButton');
          assertTrue(isVisible(autoBrowseButton));
          assertEquals(
              'Complete this task agentically', autoBrowseButton!.title);
          assertEquals(
              `Complete ${expected.title} agentically`,
              autoBrowseButton!.getAttribute('aria-label'));
          const autoBrowseIcon = autoBrowseButton!.querySelector('cr-icon');
          assertTrue(!!autoBrowseIcon);
          assertEquals('true', autoBrowseIcon.getAttribute('aria-hidden'));

          assertTrue(isVisible(item.$.ctaButton));
          assertEquals(expectedLabels[i], item.$.ctaButton.textContent.trim());
          assertEquals(
              'title', item.$.ctaButton.getAttribute('aria-describedby'));

          assertTrue(isVisible(item.$.moreActionsButton));
          assertEquals('More actions', item.$.moreActionsButton.title);
          assertEquals(
              `More actions for ${expected.title}`,
              item.$.moreActionsButton.getAttribute('aria-label'));
        }

        const usageFired = eventToPromise('usage', namedModule);
        const listenerOptions: AddEventListenerOptions = {once: true};
        namedModule.$.seeMoreLink.addEventListener(
            'click', e => e.preventDefault(), listenerOptions);
        namedModule.$.seeMoreLink.click();
        await usageFired;

        await pushTasks([]);
        assertFalse(isVisible(namedModule.$.greeting));
        assertTrue(isVisible(namedModule.$.emptyStateCard));
        assertFalse(isVisible(namedModule.$.taskList));
        assertTrue(isVisible(namedModule.$.seeMore));
        assertTrue(isVisible(namedModule.$.seeMoreLink));
        assertEquals(
            'Open full page', normalizeText(namedModule.$.seeMoreLink));
      });

  test(
      'filters active tasks, sorts by score then title, and caps list at 3',
      async () => {
        const tasks: LaunchpadTask[] = [
          createTask({id: 'low', title: 'Low Score', score: 0.2}),
          createTask({
            id: 'done',
            title: 'Completed High Score',
            status: LaunchpadTaskStatus.kCompleted,
            score: 1.0,
          }),
          createTask({id: 'tie-b', title: 'Beta Task', score: 0.8}),
          createTask({
            id: 'dismissed',
            title: 'Dismissed High Score',
            status: LaunchpadTaskStatus.kDismissed,
            score: 0.99,
          }),
          createTask({id: 'top', title: 'Top Priority', score: 0.95}),
          createTask({id: 'tie-a', title: 'Alpha Task', score: 0.8}),
          createTask({id: 'mid', title: 'Middle Score', score: 0.5}),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));

        const module = await createLaunchpadWidget();

        // Greeting reflects all 5 active tasks, excluding completed/dismissed.
        assertEquals(
            'Here are 3 of 5 to-dos to focus on',
            normalizeText(module.$.greeting));
        assertTrue(isVisible(module.$.seeMore));

        const items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item'));
        assertEquals(3, items.length);
        assertDeepEquals(
            ['Top Priority', 'Alpha Task', 'Beta Task'],
            items.map(item => item.$.title.textContent.trim()));
      });

  test('shows generating loading card while generating', async () => {
    const announced =
        eventToPromise('cr-a11y-announcer-messages-sent', document.body);
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [],
      metadata: createMetadata({isGenerating: true}),
    }));
    const module = await createLaunchpadWidget();

    assertTrue(isVisible(module.$.moduleHeader));
    assertTrue(isVisible(module.$.headerActions));
    assertTrue(module.$.refreshButton.disabled);
    assertFalse(isVisible(module.$.greeting));
    assertFalse(isVisible(module.$.emptyStateCard));
    assertFalse(isVisible(module.$.taskList));
    assertTrue(isVisible(module.$.generatingCard));
    assertFalse(isVisible(module.$.seeMore));
    assertEquals(
        'Finding your to-dos…', normalizeText(module.$.generatingTitle));
    assertEquals(3, module.shadowRoot.querySelectorAll('.shimmer-row').length);
    const announcementEvent: CrA11yAnnouncerMessagesSentEvent = await announced;
    assertDeepEquals(
        ['Finding your to-dos…'], announcementEvent.detail.messages);

    // Receiving tasks before generation completes keeps the initial shimmer
    // latched without flashing the refresh spinner or announcing again.
    let extraAnnouncements = 0;
    const onAnnouncement = () => {
      extraAnnouncements++;
    };
    document.body.addEventListener(
        'cr-a11y-announcer-messages-sent', onAnnouncement);
    try {
      const tasks: LaunchpadTask[] = [
        createTask({
          id: '1',
          title: 'Check in for your flight from LAX-OGG',
          description: 'Qatar Airways QR 572',
        }),
      ];
      await pushTasks(tasks);
      assertTrue(isVisible(module.$.generatingCard));
      assertFalse(isVisible(module.$.refreshingStatus));
      assertEquals(0, extraAnnouncements);

      await pushMetadata({
        isGenerating: false,
        lastGenerationTime: createMojoTime(FIXED_NOW_MS),
      });
    } finally {
      document.body.removeEventListener(
          'cr-a11y-announcer-messages-sent', onAnnouncement);
    }

    assertEquals(0, extraAnnouncements);
    assertTrue(isVisible(module.$.headerActions));
    assertTrue(isVisible(module.$.greeting));
    assertFalse(isVisible(module.$.generatingCard));
    assertTrue(isVisible(module.$.taskList));
    assertEquals('Updated just now', normalizeText(module.$.updatedText));
  });

  test(
      'delays initial-load shimmer by 400ms to avoid warm-cache flash',
      async () => {
        // Fast warm-cache hit resolves before 400ms: no shimmer or
        // announcement.
        const fastResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', fastResolver.promise);
        let announcements = 0;
        const onAnnouncement = () => {
          announcements++;
        };
        document.body.addEventListener(
            'cr-a11y-announcer-messages-sent', onAnnouncement);
        try {
          const fastModule = await createLaunchpadWidget();
          assertTrue(isVisible(fastModule.$.moduleHeader));
          assertFalse(isVisible(fastModule.$.headerActions));
          assertFalse(isVisible(fastModule.$.greeting));
          assertFalse(isVisible(fastModule.$.generatingCard));
          assertFalse(isVisible(fastModule.$.emptyStateCard));
          assertFalse(isVisible(fastModule.$.taskList));
          assertTrue(!!findTimeoutCall(INITIAL_LOAD_SHIMMER_DELAY_MS));

          fastResolver.resolve({
            tasks: [createTask({id: 'warm-1', title: 'Warm Cache Task'})],
            metadata: createMetadata(
                {lastGenerationTime: createMojoTime(FIXED_NOW_MS)}),
          });
          await microtasksFinished();

          assertEquals(0, announcements);
          assertTrue(windowProxy.getCallCount('clearTimeout') >= 1);
          assertFalse(isVisible(fastModule.$.generatingCard));
          assertTrue(isVisible(fastModule.$.headerActions));
          assertTrue(isVisible(fastModule.$.greeting));
          assertTrue(isVisible(fastModule.$.taskList));
        } finally {
          document.body.removeEventListener(
              'cr-a11y-announcer-messages-sent', onAnnouncement);
        }

        // Slow cold miss exceeding 400ms transitions into #generatingCard.
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        const slowResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', slowResolver.promise);

        const slowModule = await createLaunchpadWidget();
        assertFalse(isVisible(slowModule.$.generatingCard));

        const shimmerTimeout = findTimeoutCall(INITIAL_LOAD_SHIMMER_DELAY_MS);
        assertTrue(!!shimmerTimeout);
        const announced =
            eventToPromise('cr-a11y-announcer-messages-sent', document.body);
        shimmerTimeout[0]();
        await microtasksFinished();

        assertTrue(isVisible(slowModule.$.generatingCard));
        assertTrue(isVisible(slowModule.$.headerActions));
        assertTrue(slowModule.$.refreshButton.disabled);
        const announcementEvent: CrA11yAnnouncerMessagesSentEvent =
            await announced;
        assertDeepEquals(
            ['Finding your to-dos…'], announcementEvent.detail.messages);

        slowResolver.resolve({
          tasks: [createTask({id: 'cold-1', title: 'Cold Server Task'})],
          metadata: createMetadata(
              {lastGenerationTime: createMojoTime(FIXED_NOW_MS)}),
        });
        await microtasksFinished();
        assertFalse(isVisible(slowModule.$.generatingCard));
        assertTrue(isVisible(slowModule.$.taskList));
      });

  test(
      'shows header refresh status and adapts layout across widths',
      async () => {
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [],
          metadata: createMetadata({
            lastGenerationTime: createMojoTime(FIXED_NOW_MS - 5 * 60 * 1000),
          }),
        }));
        const module = await createLaunchpadWidget();

        for (const width of ['728px', '460px']) {
          module.style.width = width;
          await pushMetadata({
            isGenerating: false,
            lastGenerationTime: createMojoTime(FIXED_NOW_MS - 5 * 60 * 1000),
          });

          assertEquals('16px', getComputedStyle(module.$.greeting).fontSize);
          assertTrue(isVisible(module.$.updatedText));
          assertEquals('Updated 5m ago', normalizeText(module.$.updatedText));
          assertTrue(isVisible(module.$.refreshButton));
          assertFalse(isVisible(module.$.refreshingStatus));

          const refreshAnnounced =
              eventToPromise('cr-a11y-announcer-messages-sent', document.body);
          await pushMetadata({
            isGenerating: true,
            lastGenerationTime: createMojoTime(FIXED_NOW_MS - 5 * 60 * 1000),
          });

          assertFalse(isVisible(module.$.updatedText));
          assertFalse(isVisible(module.$.refreshButton));
          assertTrue(isVisible(module.$.refreshingStatus));
          assertTrue(isVisible(module.$.refreshSpinner));
          assertTrue(isVisible(module.$.refreshingText));
          assertEquals('Refreshing…', normalizeText(module.$.refreshingText));
          const refreshEvent: CrA11yAnnouncerMessagesSentEvent =
              await refreshAnnounced;
          assertDeepEquals(['Refreshing to-dos'], refreshEvent.detail.messages);
        }

        for (const width of ['459px', '360px', '312px']) {
          module.style.width = width;
          await pushMetadata({
            isGenerating: false,
            lastGenerationTime: createMojoTime(FIXED_NOW_MS - 5 * 60 * 1000),
          });

          assertEquals('14px', getComputedStyle(module.$.greeting).fontSize);
          assertFalse(isVisible(module.$.updatedText));
          assertTrue(isVisible(module.$.refreshButton));

          const refreshAnnounced =
              eventToPromise('cr-a11y-announcer-messages-sent', document.body);
          await pushMetadata({
            isGenerating: true,
            lastGenerationTime: createMojoTime(FIXED_NOW_MS - 5 * 60 * 1000),
          });

          assertTrue(isVisible(module.$.refreshingStatus));
          assertTrue(isVisible(module.$.refreshSpinner));
          assertFalse(isVisible(module.$.refreshingText));
          const refreshEvent: CrA11yAnnouncerMessagesSentEvent =
              await refreshAnnounced;
          assertDeepEquals(['Refreshing to-dos'], refreshEvent.detail.messages);
        }
      });

  test(
      'formats relative timestamps, handles null or invalid times, and ticks ' +
          'every 60s',
      async () => {
        const module = await createLaunchpadWidget();
        assertFalse(isVisible(module.$.updatedText));

        // Null and out-of-range Mojo timestamps keep updatedText hidden.
        for (const invalidTime
                 of [null,
                     {internalValue: 0n},
                     {internalValue: -1n},
                     {internalValue: 9223372036854775807n},
        ]) {
          await pushMetadata({lastGenerationTime: invalidTime});
          assertFalse(isVisible(module.$.updatedText));
        }

        // Valid timestamps format compactly and tick on the 60s timer.
        await pushMetadata({lastGenerationTime: createMojoTime(FIXED_NOW_MS)});
        assertEquals('Updated just now', normalizeText(module.$.updatedText));

        const tickTimer = findTimeoutCall(RELATIVE_TIME_UPDATE_INTERVAL_MS);
        assertTrue(!!tickTimer);
        windowProxy.setResultFor('currentTimeMs', FIXED_NOW_MS + 60 * 1000);
        tickTimer[0]();
        await microtasksFinished();
        assertEquals('Updated 1m ago', normalizeText(module.$.updatedText));

        // #errorStatus also updates on the 60s timer when hasError is true.
        const initialGenerationTime = createMojoTime(FIXED_NOW_MS);
        await pushMetadata({
          hasError: true,
          lastGenerationTime: initialGenerationTime,
        });
        assertEquals(
            'Couldn’t refresh · 1m ago', normalizeText(module.$.errorStatus));
        const errorTickTimer =
            findTimeoutCall(RELATIVE_TIME_UPDATE_INTERVAL_MS);
        assertTrue(!!errorTickTimer);
        windowProxy.setResultFor('currentTimeMs', FIXED_NOW_MS + 120 * 1000);
        errorTickTimer[0]();
        await microtasksFinished();
        assertEquals(
            'Couldn’t refresh · 2m ago', normalizeText(module.$.errorStatus));
        await pushMetadata({
          hasError: false,
          lastGenerationTime: initialGenerationTime,
        });

        // Hour and day formatting.
        windowProxy.setResultFor('currentTimeMs', FIXED_NOW_MS);
        await pushMetadata({
          lastGenerationTime: createMojoTime(FIXED_NOW_MS - 2 * 60 * 60 * 1000),
        });
        assertEquals('Updated 2h ago', normalizeText(module.$.updatedText));

        await pushMetadata({
          lastGenerationTime:
              createMojoTime(FIXED_NOW_MS - 3 * 24 * 60 * 60 * 1000),
        });
        assertEquals('Updated 3d ago', normalizeText(module.$.updatedText));
      });

  test(
      'ignores stale getTasks replies across observer updates and disconnect',
      async () => {
        const getTasksResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', getTasksResolver.promise);
        const module = await createLaunchpadWidget();

        // Observer delivers live tasks and metadata before getTasks resolves.
        await pushTasks([createTask({id: 'live-1', title: 'Live Task'})]);
        await pushMetadata({
          lastGenerationTime: createMojoTime(FIXED_NOW_MS),
        });
        assertTrue(isVisible(module.$.taskList));
        assertEquals(
            'Live Task',
            module.$.taskList.shadowRoot
                .querySelector(
                    'ntp-launchpad-task-item')!.$.title.textContent.trim());

        // Stale getTasks resolution must not clobber live state.
        getTasksResolver.resolve({
          tasks: [createTask({id: 'stale-1', title: 'Stale Task'})],
          metadata: createMetadata({lastGenerationTime: null}),
        });
        await microtasksFinished();
        assertEquals(
            'Live Task',
            module.$.taskList.shadowRoot
                .querySelector(
                    'ntp-launchpad-task-item')!.$.title.textContent.trim());
        assertEquals('Updated just now', normalizeText(module.$.updatedText));

        // Disconnect removes observer listeners and cancels pending 60s timer.
        windowProxy.resetResolver('clearTimeout');
        module.remove();
        assertEquals(1, windowProxy.getCallCount('clearTimeout'));

        await pushTasks([createTask({id: 'after-1', title: 'After Remove'})]);
        assertEquals(
            'Live Task',
            module.$.taskList.shadowRoot
                .querySelector(
                    'ntp-launchpad-task-item')!.$.title.textContent.trim());
      });

  test(
      'suppresses refresh spinner announcement while awaiting initial load',
      async () => {
        const getTasksResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', getTasksResolver.promise);
        const module = await createLaunchpadWidget();
        assertFalse(isVisible(module.$.headerActions));

        // Observer reports an in-place refresh while getTasks() is still
        // pending: #headerActions is hidden so no refresh announcement fires,
        // and exceeding the 400ms delay announces only initial generation.
        const shimmerAnnounced =
            eventToPromise('cr-a11y-announcer-messages-sent', document.body);
        await pushMetadata({
          isGenerating: true,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS),
        });
        assertFalse(isVisible(module.$.headerActions));
        assertFalse(isVisible(module.$.refreshingStatus));

        const shimmerTimeout = findTimeoutCall(INITIAL_LOAD_SHIMMER_DELAY_MS);
        assertTrue(!!shimmerTimeout);
        shimmerTimeout[0]();
        await microtasksFinished();
        assertTrue(isVisible(module.$.generatingCard));
        assertTrue(isVisible(module.$.headerActions));
        assertFalse(isVisible(module.$.updatedText));
        const shimmerEvent: CrA11yAnnouncerMessagesSentEvent =
            await shimmerAnnounced;
        assertDeepEquals(
            ['Finding your to-dos…'], shimmerEvent.detail.messages);

        // Once getTasks() resolves while still generating, #refreshingStatus
        // becomes visible and announces the active refresh once.
        const refreshAnnounced =
            eventToPromise('cr-a11y-announcer-messages-sent', document.body);
        getTasksResolver.resolve({
          tasks: [createTask({id: 'cached-1', title: 'Cached Task'})],
          metadata: createMetadata({
            isGenerating: true,
            lastGenerationTime: createMojoTime(FIXED_NOW_MS),
          }),
        });
        await microtasksFinished();
        assertTrue(isVisible(module.$.headerActions));
        assertTrue(isVisible(module.$.refreshingStatus));
        const refreshEvent: CrA11yAnnouncerMessagesSentEvent =
            await refreshAnnounced;
        assertDeepEquals(['Refreshing to-dos'], refreshEvent.detail.messages);
      });

  test(
      'defers initial vs refresh latching until getTasks resolves',
      async () => {
        // Early {isGenerating: true, lastGenerationTime: null} before
        // getTasks() resolves must not prematurely latch 'initial' and hide
        // cached tasks behind #generatingCard.
        const cachedResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', cachedResolver.promise);
        const module = await createLaunchpadWidget();
        assertFalse(isVisible(module.$.generatingCard));

        const refreshAnnounced =
            eventToPromise('cr-a11y-announcer-messages-sent', document.body);
        await pushMetadata({isGenerating: true, lastGenerationTime: null});
        assertFalse(isVisible(module.$.generatingCard));
        assertFalse(isVisible(module.$.headerActions));
        assertFalse(isVisible(module.$.refreshingStatus));

        cachedResolver.resolve({
          tasks: [createTask({id: 'cached-1', title: 'Cached Task'})],
          metadata:
              createMetadata({isGenerating: true, lastGenerationTime: null}),
        });
        await microtasksFinished();
        assertFalse(isVisible(module.$.generatingCard));
        assertTrue(isVisible(module.$.taskList));
        assertTrue(isVisible(module.$.headerActions));
        assertTrue(isVisible(module.$.refreshingStatus));
        const refreshEvent: CrA11yAnnouncerMessagesSentEvent =
            await refreshAnnounced;
        assertDeepEquals(['Refreshing to-dos'], refreshEvent.detail.messages);

        // When getTasks() resolves with an empty cache and null timestamp, the
        // deferred cycle latches to 'initial' and shows #generatingCard.
        module.remove();
        const emptyResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', emptyResolver.promise);
        const emptyModule = await createLaunchpadWidget();

        const initialAnnounced =
            eventToPromise('cr-a11y-announcer-messages-sent', document.body);
        await pushMetadata({isGenerating: true, lastGenerationTime: null});
        assertFalse(isVisible(emptyModule.$.generatingCard));

        emptyResolver.resolve({
          tasks: [],
          metadata:
              createMetadata({isGenerating: true, lastGenerationTime: null}),
        });
        await microtasksFinished();
        assertTrue(isVisible(emptyModule.$.generatingCard));
        assertTrue(isVisible(emptyModule.$.headerActions));
        assertTrue(emptyModule.$.refreshButton.disabled);
        assertFalse(isVisible(emptyModule.$.taskList));
        const initialEvent: CrA11yAnnouncerMessagesSentEvent =
            await initialAnnounced;
        assertDeepEquals(
            ['Finding your to-dos…'], initialEvent.detail.messages);
      });

  test(
      'recovers from getTasks failure and ignores late rejection after remove',
      async () => {
        const getTasksResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', getTasksResolver.promise);
        const module = await createLaunchpadWidget();
        const shimmerAnnounced = listenForAnnouncement();
        const shimmerTimeout = findTimeoutCall(INITIAL_LOAD_SHIMMER_DELAY_MS);
        assertTrue(!!shimmerTimeout);
        shimmerTimeout[0]();
        await microtasksFinished();
        assertTrue(isVisible(module.$.generatingCard));
        assertTrue(isVisible(module.$.headerActions));
        assertFalse(isVisible(module.$.updatedText));
        await assertAnnounced(shimmerAnnounced, ['Finding your to-dos…']);

        const errorAnnounced = listenForAnnouncement();
        getTasksResolver.reject(new Error('Mojo failure'));
        await microtasksFinished();
        assertTrue(isVisible(module.$.headerActions));
        assertFalse(isVisible(module.$.greeting));
        assertFalse(isVisible(module.$.emptyStateCard));
        assertTrue(isVisible(module.$.errorStateCard));
        assertEquals(
            'cr:error',
            module.shadowRoot.querySelector('#errorStateIcon')!.getAttribute(
                'icon'));
        const errorTitle =
            module.shadowRoot.querySelector<HTMLElement>('#errorStateTitle')!;
        assertEquals('Couldn’t load your to-dos', normalizeText(errorTitle));
        assertEquals(
            'Check your connection or try refreshing again in a moment.',
            normalizeText(
                module.shadowRoot.querySelector('#errorStateDescription')!));
        assertEquals(
            'Refresh', normalizeText(module.$.errorStateRefreshButton));
        assertFalse(isVisible(module.$.generatingCard));
        assertFalse(isVisible(module.$.errorStatus));
        assertFalse(isVisible(module.$.updatedText));
        assertTrue(isVisible(module.$.seeMore));
        assertTrue(isVisible(module.$.seeSampleTodosLink));
        assertFalse(isVisible(module.$.seeMoreLink));
        await assertAnnounced(errorAnnounced, ['Failed to update to-dos']);
        module.style.width = '312px';
        assertTrue(isVisible(module.$.errorStateCard));
        assertFalse(isVisible(module.$.updatedText));

        // Clicking "See sample to-dos" from the error state shows sample tasks,
        // and clicking "Back" returns to the error state.
        module.$.seeSampleTodosLink.click();
        await microtasksFinished();
        assertFalse(isVisible(module.$.errorStateCard));
        assertFalse(isVisible(module.$.errorStatus));
        assertTrue(isVisible(module.$.greeting));
        assertTrue(isVisible(module.$.taskList));
        assertTrue(isVisible(module.$.sampleBackLink));
        assertFalse(isVisible(module.$.seeMoreLink));
        assertFalse(isVisible(module.$.seeSampleTodosLink));

        module.$.sampleBackLink.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.errorStateCard));
        assertFalse(isVisible(module.$.previewBadge));
        assertFalse(isVisible(module.$.taskList));
        assertTrue(isVisible(module.$.seeSampleTodosLink));
        assertFalse(isVisible(module.$.sampleBackLink));
        assertEquals(
            module.$.seeSampleTodosLink, module.shadowRoot.activeElement);

        // Stale getTasks() rejection after newer observer metadata arrives
        // finishes initial load without clobbering the observer status.
        module.remove();
        const staleMetaResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', staleMetaResolver.promise);
        const staleMetaModule = await createLaunchpadWidget();
        await pushMetadata({
          isGenerating: false,
          hasError: false,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS),
        });
        staleMetaResolver.reject(new Error('Stale metadata failure'));
        await microtasksFinished();
        assertTrue(isVisible(staleMetaModule.$.headerActions));
        assertTrue(isVisible(staleMetaModule.$.emptyStateCard));
        assertFalse(isVisible(staleMetaModule.$.errorStatus));
        assertEquals(
            'Updated just now', normalizeText(staleMetaModule.$.updatedText));

        // Disconnect while initial fetch + 400ms shimmer timer are in flight.
        staleMetaModule.remove();
        const pendingResolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', pendingResolver.promise);
        const removedModule = await createLaunchpadWidget();
        windowProxy.resetResolver('clearTimeout');
        removedModule.remove();
        assertTrue(windowProxy.getCallCount('clearTimeout') >= 1);
        pendingResolver.reject(new Error('Late failure'));
        await microtasksFinished();
        assertFalse(isVisible(removedModule.$.generatingCard));
        assertTrue(removedModule.$.errorStatus.hidden);
      });

  test(
      'clicking refresh triggers generateTasks and uses shimmer vs spinner',
      async () => {
        // From initial ungenerated empty state, refresh shows full shimmer.
        const module = await createLaunchpadWidget();
        const firstGenResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', firstGenResolver.promise);

        let usageCount = 0;
        const onUsage = () => {
          usageCount++;
        };
        module.addEventListener('usage', onUsage);
        try {
          // Rapid duplicate clicks before Lit flushes `disabled` exercise
          // `onRefreshButtonClick_()`'s `isGenerating_()` guard.
          module.$.refreshButton.click();
          module.$.refreshButton.click();
          await microtasksFinished();

          assertEquals(1, usageCount);
          assertEquals(1, handler.getCallCount('generateTasks'));
          assertTrue(isVisible(module.$.generatingCard));
          assertFalse(isVisible(module.$.refreshingStatus));
          assertTrue(module.$.refreshButton.disabled);

          // Disabled-button clicks while generating are also ignored.
          module.$.refreshButton.click();
          await microtasksFinished();
          assertEquals(1, usageCount);
          assertEquals(1, handler.getCallCount('generateTasks'));
        } finally {
          module.removeEventListener('usage', onUsage);
        }

        // Successful generateTasks without a server timestamp does not
        // fabricate a client-side timestamp, and observer completion settles
        // the UI immediately even before the RPC reply resolves.
        await pushMetadata({isGenerating: true});
        await pushTasks([createTask({id: 'gen-1', title: 'Generated Task'})]);
        await pushMetadata({isGenerating: false, lastGenerationTime: null});
        assertFalse(isVisible(module.$.generatingCard));
        assertTrue(isVisible(module.$.taskList));
        assertFalse(module.$.refreshButton.disabled);
        assertFalse(isVisible(module.$.updatedText));

        firstGenResolver.resolve({success: true});
        await microtasksFinished();

        assertFalse(isVisible(module.$.generatingCard));
        assertTrue(isVisible(module.$.taskList));
        assertFalse(module.$.refreshButton.disabled);
        assertFalse(isVisible(module.$.updatedText));

        // With existing tasks, refresh uses the compact header spinner.
        const secondGenResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', secondGenResolver.promise);
        const secondUsageFired = eventToPromise('usage', module);
        module.$.refreshButton.click();
        await secondUsageFired;
        await microtasksFinished();

        assertEquals(2, handler.getCallCount('generateTasks'));
        assertFalse(isVisible(module.$.generatingCard));
        assertTrue(isVisible(module.$.refreshingStatus));
        assertTrue(isVisible(module.$.taskList));

        await pushMetadata({isGenerating: true});
        await pushMetadata({
          isGenerating: false,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS),
        });
        assertFalse(isVisible(module.$.refreshingStatus));
        assertTrue(isVisible(module.$.refreshButton));
        assertFalse(module.$.refreshButton.disabled);
        assertEquals('Updated just now', normalizeText(module.$.updatedText));

        secondGenResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(isVisible(module.$.refreshingStatus));
        assertTrue(isVisible(module.$.refreshButton));
        assertEquals('Updated just now', normalizeText(module.$.updatedText));

        // Clicks while a remote generation is already active are ignored both
        // before #refreshButton is disabled (during initial load) and once
        // disabled during an active remote cycle.
        module.remove();
        handler.resetResolver('generateTasks');
        const pendingLoad = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', pendingLoad.promise);
        const remoteModule = await createLaunchpadWidget();
        let remoteUsageCount = 0;
        const onRemoteUsage = () => {
          remoteUsageCount++;
        };
        remoteModule.addEventListener('usage', onRemoteUsage);
        try {
          await pushMetadata({isGenerating: true});
          assertFalse(remoteModule.$.refreshButton.disabled);
          remoteModule.$.refreshButton.click();
          await microtasksFinished();
          assertEquals(0, remoteUsageCount);
          assertEquals(0, handler.getCallCount('generateTasks'));

          pendingLoad.resolve({
            tasks: [createTask({id: 'gen-1', title: 'Generated Task'})],
            metadata: createMetadata({
              isGenerating: true,
              lastGenerationTime: createMojoTime(FIXED_NOW_MS),
            }),
          });
          await microtasksFinished();
          assertTrue(remoteModule.$.refreshButton.disabled);
          remoteModule.$.refreshButton.click();
          await microtasksFinished();
          assertEquals(0, remoteUsageCount);
          assertEquals(0, handler.getCallCount('generateTasks'));
        } finally {
          remoteModule.removeEventListener('usage', onRemoteUsage);
        }
      });

  test(
      'shows compact error status while keeping cached tasks and retry enabled',
      async () => {
        const cachedTasks: LaunchpadTask[] = [
          createTask({id: 'cached-1', title: 'Cached Task'}),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: cachedTasks,
          metadata: createMetadata({
            lastGenerationTime: createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000),
          }),
        }));
        const module = await createLaunchpadWidget();
        module.style.width = '728px';
        assertFalse(isVisible(module.$.errorStatus));
        assertEquals('Updated 2m ago', normalizeText(module.$.updatedText));

        // Failed generateTasks() surfaces compact error and announces it
        // without wiping tasks.
        const failGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', failGen.promise);
        const refreshAnnounced = listenForAnnouncement();
        module.$.refreshButton.click();
        await microtasksFinished();
        await assertAnnounced(refreshAnnounced, ['Refreshing to-dos']);

        const errorAnnounced = listenForAnnouncement();
        failGen.resolve({success: false});
        await microtasksFinished();

        assertFalse(isVisible(module.$.updatedText));
        assertTrue(isVisible(module.$.refreshButton));
        assertFalse(module.$.refreshButton.disabled);
        assertTrue(isVisible(module.$.taskList));
        assertTrue(isVisible(module.$.errorStatus));
        assertEquals('img', module.$.errorStatus.getAttribute('role'));
        assertEquals(
            'Couldn’t refresh · 2m ago',
            module.$.errorStatus.getAttribute('title'));
        assertEquals(
            'Couldn’t refresh · 2m ago',
            module.$.errorStatus.getAttribute('aria-label'));
        assertEquals(
            'Couldn’t refresh · 2m ago', normalizeText(module.$.errorStatus));
        await assertAnnounced(errorAnnounced, ['Failed to update to-dos']);

        // Error status icon remains visible and within bounds at 1-column
        // widths (< 460px) while status text and #updatedText are hidden.
        for (const width of ['459px', '360px', '312px']) {
          module.style.width = width;
          assertTrue(isVisible(module.$.errorStatus));
          assertEquals(
              'Couldn’t refresh · 2m ago',
              module.$.errorStatus.getAttribute('title'));
          assertEquals(
              'Couldn’t refresh · 2m ago',
              module.$.errorStatus.getAttribute('aria-label'));
          assertFalse(
              isVisible(module.shadowRoot.querySelector('#errorStatusText')));
          assertFalse(isVisible(module.$.updatedText));
          assertTrue(isVisible(module.$.refreshButton));
          const moduleRect = module.getBoundingClientRect();
          const errorRect = module.$.errorStatus.getBoundingClientRect();
          assertTrue(errorRect.width > 0);
          assertTrue(errorRect.right <= moduleRect.right + 1);
        }
        module.style.width = '728px';

        // Remote error via observer also announces error and preserves cached
        // tasks.
        const remoteRefreshAnnounced = listenForAnnouncement();
        await pushMetadata({isGenerating: true});
        assertFalse(isVisible(module.$.errorStatus));
        assertFalse(isVisible(module.$.updatedText));
        await assertAnnounced(remoteRefreshAnnounced, ['Refreshing to-dos']);

        const remoteErrorAnnounced = listenForAnnouncement();
        await pushMetadata({
          isGenerating: false,
          hasError: true,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000),
        });
        assertTrue(isVisible(module.$.errorStatus));
        assertEquals(
            'Couldn’t refresh · 2m ago', normalizeText(module.$.errorStatus));
        assertFalse(isVisible(module.$.updatedText));
        assertTrue(isVisible(module.$.taskList));
        await assertAnnounced(
            remoteErrorAnnounced, ['Failed to update to-dos']);

        // With cached tasks and no lastGenerationTime, error status omits the
        // relative age suffix.
        await pushMetadata({
          isGenerating: false,
          hasError: true,
          lastGenerationTime: null,
        });
        assertTrue(isVisible(module.$.errorStatus));
        assertEquals('Couldn’t refresh', normalizeText(module.$.errorStatus));
        assertEquals(
            'Couldn’t refresh', module.$.errorStatus.getAttribute('title'));
        assertEquals(
            'Couldn’t refresh',
            module.$.errorStatus.getAttribute('aria-label'));
        assertFalse(isVisible(module.$.updatedText));

        // Successful retry clears error immediately on RPC success and updates
        // timestamp once observer metadata arrives.
        handler.setResultFor('generateTasks', Promise.resolve({success: true}));
        module.$.refreshButton.click();
        await microtasksFinished();
        assertFalse(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));
        await pushMetadata({
          isGenerating: false,
          hasError: false,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS),
        });
        assertFalse(isVisible(module.$.errorStatus));
        assertEquals('Updated just now', normalizeText(module.$.updatedText));
      });

  test(
      'ignores stale generateTasks reply superseded by remote generation',
      async () => {
        const lastGenerationTime = createMojoTime(FIXED_NOW_MS);
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [createTask({id: 'live-1', title: 'Live Task'})],
          metadata: createMetadata({lastGenerationTime}),
        }));
        const module = await createLaunchpadWidget();

        // Cycle 1 completes over observer pipe, Cycle 2 fails remotely before
        // Cycle 1 RPC reply arrives: UI settles on each observer completion and
        // stale success must not clear Cycle 2 error.
        const gen1Resolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', gen1Resolver.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        await pushMetadata({isGenerating: true, lastGenerationTime});
        await pushMetadata({isGenerating: false, lastGenerationTime});
        assertFalse(isVisible(module.$.refreshingStatus));
        assertTrue(isVisible(module.$.refreshButton));
        assertFalse(module.$.refreshButton.disabled);

        await pushMetadata({isGenerating: true, lastGenerationTime});
        assertTrue(isVisible(module.$.refreshingStatus));
        await pushMetadata(
            {isGenerating: false, hasError: true, lastGenerationTime});
        assertFalse(isVisible(module.$.refreshingStatus));
        assertTrue(isVisible(module.$.errorStatus));
        assertEquals(
            'Couldn’t refresh · just now', normalizeText(module.$.errorStatus));
        assertTrue(isVisible(module.$.refreshButton));

        gen1Resolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(isVisible(module.$.errorStatus));
        assertEquals(
            'Couldn’t refresh · just now', normalizeText(module.$.errorStatus));

        // User can start a new refresh as soon as observer reports completion,
        // and the previous cycle's late failure reply does not interfere.
        const firstRetry = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', firstRetry.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        assertEquals(2, handler.getCallCount('generateTasks'));
        await pushMetadata({isGenerating: true, lastGenerationTime});
        await pushMetadata(
            {isGenerating: false, hasError: false, lastGenerationTime});
        assertFalse(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));
        assertFalse(module.$.refreshButton.disabled);
        assertEquals('Updated just now', normalizeText(module.$.updatedText));

        const secondRetry = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', secondRetry.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        assertEquals(3, handler.getCallCount('generateTasks'));
        assertTrue(isVisible(module.$.refreshingStatus));

        firstRetry.resolve({success: false});
        await microtasksFinished();
        assertTrue(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));

        secondRetry.resolve({success: true});
        await microtasksFinished();
        assertFalse(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));
        assertEquals('Updated just now', normalizeText(module.$.updatedText));

        // A late generateTasks() rejection after observer completion must not
        // clear a subsequent remote generation or surface a false error.
        const lateReject = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', lateReject.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        await pushMetadata({isGenerating: true, lastGenerationTime});
        await pushMetadata(
            {isGenerating: false, hasError: false, lastGenerationTime});
        assertFalse(isVisible(module.$.refreshingStatus));

        await pushMetadata({isGenerating: true, lastGenerationTime});
        assertTrue(isVisible(module.$.refreshingStatus));

        lateReject.reject(new Error('Late Mojo error'));
        await microtasksFinished();
        assertTrue(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));
        assertFalse(isVisible(module.$.refreshButton));

        await pushMetadata(
            {isGenerating: false, hasError: false, lastGenerationTime});
        assertFalse(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));
        assertTrue(isVisible(module.$.refreshButton));
      });

  test(
      'keeps refresh active across delayed false metadata and early RPC ' +
          'success until observer completes',
      async () => {
        const lastGenerationTime = createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000);
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [createTask({id: 'cached-1', title: 'Cached Task'})],
          metadata: createMetadata({lastGenerationTime}),
        }));
        const module = await createLaunchpadWidget();

        const genResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', genResolver.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.refreshingStatus));

        // Delayed isGenerating: false while generationState_ is 'local-pending'
        // must not end the pending local refresh.
        await pushMetadata({isGenerating: false, lastGenerationTime});
        assertTrue(isVisible(module.$.refreshingStatus));
        assertTrue(module.$.refreshButton.disabled);

        // Early {success: true} while observer-confirmed generation is active
        // ('local-started') keeps the spinner active until the observer reports
        // completion.
        await pushMetadata({isGenerating: true, lastGenerationTime});
        genResolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(isVisible(module.$.refreshingStatus));
        assertTrue(module.$.refreshButton.disabled);

        await pushMetadata({
          isGenerating: false,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS),
        });
        assertFalse(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));
        assertFalse(module.$.refreshButton.disabled);
        assertEquals('Updated just now', normalizeText(module.$.updatedText));
      });

  test(
      'ignores stale reconnect getTasks metadata after local refresh starts',
      async () => {
        const lastGenerationTime = createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000);
        const cachedTasks: LaunchpadTask[] = [
          createTask({id: 'cached-1', title: 'Cached Task'}),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: cachedTasks,
          metadata: createMetadata({lastGenerationTime}),
        }));
        const module = await createLaunchpadWidget();

        // Late resolution of a superseded reconnect getTasks() while local
        // refresh is active must not clobber generation state, timestamp, or
        // error status.
        module.remove();
        const staleResolveGetTasks = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', staleResolveGetTasks.promise);
        document.body.append(module);
        await microtasksFinished();

        const firstGenResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', firstGenResolver.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.refreshingStatus));

        staleResolveGetTasks.resolve({
          tasks: cachedTasks,
          metadata: createMetadata({
            isGenerating: false,
            hasError: true,
            lastGenerationTime: null,
          }),
        });
        await microtasksFinished();
        assertTrue(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));

        firstGenResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));
        assertEquals('Updated 2m ago', normalizeText(module.$.updatedText));

        // Late rejection of a superseded reconnect getTasks() must not surface
        // an error because refresh bumped generationStateEpoch_.
        module.remove();
        const reconnectGetTasks = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', reconnectGetTasks.promise);
        document.body.append(module);
        await microtasksFinished();

        const secondGenResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', secondGenResolver.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        secondGenResolver.resolve({success: true});
        await microtasksFinished();

        reconnectGetTasks.reject(new Error('Stale reconnect failure'));
        await microtasksFinished();
        assertFalse(isVisible(module.$.errorStatus));
        assertEquals('Updated 2m ago', normalizeText(module.$.updatedText));
      });

  test(
      'hydrates error from getTasks metadata and suppresses error while ' +
          'loading or retrying',
      async () => {
        const lastGenerationTime = createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000);
        const hydratedErrorAnnounced = listenForAnnouncement();
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [createTask({id: 'cached-1', title: 'Cached Task'})],
          metadata: createMetadata({hasError: true, lastGenerationTime}),
        }));
        const module = await createLaunchpadWidget();
        assertTrue(isVisible(module.$.errorStatus));
        assertEquals(
            'Couldn’t refresh · 2m ago', normalizeText(module.$.errorStatus));
        await assertAnnounced(
            hydratedErrorAnnounced, ['Failed to update to-dos']);

        // Retrying hides #errorStatus immediately while generationState_ is
        // 'local-pending' (before any observer update) and re-announces on
        // failure.
        const retryResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', retryResolver.promise);
        const retryRefreshAnnounced = listenForAnnouncement();
        module.$.refreshButton.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.refreshingStatus));
        assertFalse(isVisible(module.$.errorStatus));
        await assertAnnounced(retryRefreshAnnounced, ['Refreshing to-dos']);

        const retryErrorAnnounced = listenForAnnouncement();
        retryResolver.resolve({success: false});
        await microtasksFinished();
        assertTrue(isVisible(module.$.errorStatus));
        await assertAnnounced(retryErrorAnnounced, ['Failed to update to-dos']);

        // Remote hasError: true stays suppressed while isBodyHidden_() is true
        // during initial load and surfaces once getTasks() resolves.
        module.remove();
        const pendingGetTasks = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', pendingGetTasks.promise);
        const initialErrorAnnounced = listenForAnnouncement();
        const loadingModule = await createLaunchpadWidget();
        await pushMetadata({
          isGenerating: false,
          hasError: true,
          lastGenerationTime,
        });
        assertFalse(isVisible(loadingModule.$.errorStatus));

        pendingGetTasks.resolve({
          tasks: [createTask({id: 'cached-1', title: 'Cached Task'})],
          metadata: createMetadata({hasError: false, lastGenerationTime}),
        });
        await microtasksFinished();
        assertTrue(isVisible(loadingModule.$.errorStatus));
        await assertAnnounced(
            initialErrorAnnounced, ['Failed to update to-dos']);
      });

  test(
      'surfaces error on generateTasks rejection and ignores replies after ' +
          'disconnect',
      async () => {
        const cachedTasks: LaunchpadTask[] = [
          createTask({id: 'cached-1', title: 'Cached Task'}),
        ];
        const lastGenerationTime = createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000);
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: cachedTasks,
          metadata: createMetadata({lastGenerationTime}),
        }));
        const module = await createLaunchpadWidget();

        const rejectGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', rejectGen.promise);
        const refreshAnnounced = listenForAnnouncement();
        module.$.refreshButton.click();
        await microtasksFinished();
        await assertAnnounced(refreshAnnounced, ['Refreshing to-dos']);

        const errorAnnounced = listenForAnnouncement();
        rejectGen.reject(new Error('Mojo pipe closed'));
        await microtasksFinished();
        assertTrue(isVisible(module.$.errorStatus));
        assertEquals(
            'Couldn’t refresh · 2m ago', normalizeText(module.$.errorStatus));
        assertFalse(isVisible(module.$.updatedText));
        assertFalse(module.$.refreshButton.disabled);
        assertTrue(isVisible(module.$.taskList));
        await assertAnnounced(errorAnnounced, ['Failed to update to-dos']);

        // Rejecting or resolving {success: false} after
        // onTasksGenerationStateChanged({isGenerating: true}) transitions back
        // to idle and surfaces #errorStatus instead of wedging in the spinner
        // state.
        const midGenFailures:
            Array<(resolver: PromiseResolver<{success: boolean}>) => void> = [
              resolver =>
                  resolver.reject(new Error('Mojo pipe closed mid-generation')),
              resolver => resolver.resolve({success: false}),
            ];
        for (const failGeneration of midGenFailures) {
          const midGenResolver = new PromiseResolver<{success: boolean}>();
          handler.setResultFor('generateTasks', midGenResolver.promise);
          const midGenRefreshAnnounced = listenForAnnouncement();
          module.$.refreshButton.click();
          await microtasksFinished();
          await assertAnnounced(midGenRefreshAnnounced, ['Refreshing to-dos']);
          await pushMetadata({isGenerating: true, lastGenerationTime});
          assertTrue(isVisible(module.$.refreshingStatus));

          const midGenErrorAnnounced = listenForAnnouncement();
          failGeneration(midGenResolver);
          await microtasksFinished();
          assertFalse(isVisible(module.$.refreshingStatus));
          assertTrue(isVisible(module.$.errorStatus));
          assertEquals(
              'Couldn’t refresh · 2m ago', normalizeText(module.$.errorStatus));
          assertTrue(isVisible(module.$.refreshButton));
          assertFalse(module.$.refreshButton.disabled);
          assertFalse(isVisible(module.$.updatedText));
          assertTrue(isVisible(module.$.taskList));
          await assertAnnounced(
              midGenErrorAnnounced, ['Failed to update to-dos']);
        }

        // Disconnecting during an in-flight generateTasks() clears transient
        // loading/error state and ignores late rejections.
        const pendingGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', pendingGen.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.refreshingStatus));

        module.remove();
        await microtasksFinished();
        assertTrue(module.$.refreshingStatus.hidden);
        assertTrue(module.$.errorStatus.hidden);
        assertFalse(module.$.refreshButton.disabled);
        assertEquals('Updated 2m ago', normalizeText(module.$.updatedText));

        pendingGen.reject(new Error('Disconnected'));
        await microtasksFinished();
        assertTrue(module.$.refreshingStatus.hidden);
        assertTrue(module.$.errorStatus.hidden);
        assertFalse(module.$.updatedText.hidden);
        assertEquals('Updated 2m ago', normalizeText(module.$.updatedText));

        // Synchronous disconnect inside a 'usage' listener skips the RPC.
        const usageRemovedModule = await createLaunchpadWidget();
        handler.resetResolver('generateTasks');
        usageRemovedModule.addEventListener('usage', () => {
          usageRemovedModule.remove();
        }, {once: true});
        usageRemovedModule.$.refreshButton.click();
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('generateTasks'));
        assertTrue(usageRemovedModule.$.refreshingStatus.hidden);

        // Reconnecting invalidates prior generateEpoch_ even while connected.
        const staleGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', staleGen.promise);
        document.body.append(module);
        await microtasksFinished();
        module.$.refreshButton.click();
        await microtasksFinished();
        module.remove();
        document.body.append(module);
        await microtasksFinished();

        staleGen.reject(new Error('Stale epoch failure'));
        await microtasksFinished();
        assertFalse(isVisible(module.$.errorStatus));
        assertEquals('Updated 2m ago', normalizeText(module.$.updatedText));

        // Disconnecting during a started generation with focused #refreshButton
        // resets generationState_ and restoreRefreshFocus_ so reconnect does
        // not stay stuck refreshing or steal focus.
        const activeGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', activeGen.promise);
        module.$.refreshButton.focus();
        module.$.refreshButton.click();
        await microtasksFinished();
        await pushMetadata({isGenerating: true, lastGenerationTime});
        assertTrue(isVisible(module.$.refreshingStatus));

        module.remove();
        await microtasksFinished();
        assertTrue(module.$.refreshingStatus.hidden);
        assertFalse(module.$.refreshButton.disabled);

        const reconnectTasks = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', reconnectTasks.promise);
        document.body.append(module);
        await microtasksFinished();
        assertFalse(isVisible(module.$.refreshingStatus));
        assertFalse(module.$.refreshButton.disabled);

        reconnectTasks.resolve({
          tasks: cachedTasks,
          metadata: createMetadata({lastGenerationTime}),
        });
        await microtasksFinished();
        assertFalse(module.shadowRoot.activeElement === module.$.refreshButton);
      });

  test(
      'restores focus to refreshButton after refresh unless focus moved',
      async () => {
        const cachedTasks: LaunchpadTask[] = [
          createTask({id: 'cached-1', title: 'Cached Task'}),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: cachedTasks,
          metadata: createMetadata({
            lastGenerationTime: createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000),
          }),
        }));
        const module = await createLaunchpadWidget();

        // When keyboard activation drops focus to document.body while
        // #refreshButton is hidden/disabled, focus returns on completion.
        const firstGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', firstGen.promise);
        module.$.refreshButton.focus();
        assertEquals(module.$.refreshButton, module.shadowRoot.activeElement);
        module.$.refreshButton.click();
        await microtasksFinished();
        assertTrue(module.$.refreshButton.disabled);
        assertFalse(isVisible(module.$.refreshButton));

        firstGen.resolve({success: true});
        await microtasksFinished();
        assertEquals(module.$.refreshButton, module.shadowRoot.activeElement);

        // If the user moves focus elsewhere during refresh, do not steal it.
        const secondGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', secondGen.promise);
        module.$.refreshButton.focus();
        module.$.refreshButton.click();
        await microtasksFinished();

        const item = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;
        item.$.ctaButton.focus();
        assertEquals(item.$.ctaButton, item.shadowRoot.activeElement);

        secondGen.resolve({success: true});
        await microtasksFinished();
        assertEquals(item.$.ctaButton, item.shadowRoot.activeElement);
        assertFalse(module.shadowRoot.activeElement === module.$.refreshButton);

        // Observer-driven completion restores focus before the RPC reply
        // resolves, and the late reply does not steal focus if moved later.
        const observerGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', observerGen.promise);
        module.$.refreshButton.focus();
        module.$.refreshButton.click();
        await microtasksFinished();
        await pushMetadata({isGenerating: true});
        await pushMetadata({
          isGenerating: false,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS),
        });
        assertEquals(module.$.refreshButton, module.shadowRoot.activeElement);
        item.$.ctaButton.focus();
        observerGen.resolve({success: true});
        await microtasksFinished();
        assertEquals(item.$.ctaButton, item.shadowRoot.activeElement);

        // Error outcomes ({success: false} and rejection) also restore focus.
        const failedGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', failedGen.promise);
        module.$.refreshButton.focus();
        module.$.refreshButton.click();
        await microtasksFinished();
        failedGen.resolve({success: false});
        await microtasksFinished();
        assertEquals(module.$.refreshButton, module.shadowRoot.activeElement);

        const rejectedGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', rejectedGen.promise);
        module.$.refreshButton.focus();
        module.$.refreshButton.click();
        await microtasksFinished();
        rejectedGen.reject(new Error('Mojo failure'));
        await microtasksFinished();
        assertEquals(module.$.refreshButton, module.shadowRoot.activeElement);

        // Activating refresh when #refreshButton did not have focus must not
        // pull focus to #refreshButton on completion.
        module.$.refreshButton.blur();
        assertEquals(document.body, document.activeElement);
        const unfocusedGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', unfocusedGen.promise);
        module.$.refreshButton.click();
        await microtasksFinished();
        unfocusedGen.resolve({success: true});
        await microtasksFinished();
        assertEquals(null, module.shadowRoot.activeElement);
      });

  test(
      'initial-generation refresh failure shows error, announces, and ' +
          'restores focus',
      async () => {
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [],
          metadata: createMetadata(),
        }));
        const emptyModule = await createLaunchpadWidget();
        const emptyFailGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', emptyFailGen.promise);
        const emptyGeneratingAnnounced = listenForAnnouncement();
        emptyModule.$.refreshButton.focus();
        emptyModule.$.refreshButton.click();
        await microtasksFinished();
        assertTrue(isVisible(emptyModule.$.generatingCard));
        assertTrue(isVisible(emptyModule.$.headerActions));
        assertTrue(emptyModule.$.refreshButton.disabled);
        assertFalse(isVisible(emptyModule.$.errorStatus));
        await assertAnnounced(
            emptyGeneratingAnnounced, ['Finding your to-dos…']);

        const emptyErrorAnnounced = listenForAnnouncement();
        emptyFailGen.resolve({success: false});
        await microtasksFinished();
        assertFalse(isVisible(emptyModule.$.generatingCard));
        assertTrue(isVisible(emptyModule.$.headerActions));
        assertFalse(isVisible(emptyModule.$.emptyStateCard));
        assertTrue(isVisible(emptyModule.$.errorStateCard));
        assertFalse(isVisible(emptyModule.$.errorStatus));
        assertTrue(isVisible(emptyModule.$.errorStateRefreshButton));
        const errorRefreshIcon =
            emptyModule.shadowRoot.querySelector<HTMLElement>(
                '#errorStateRefreshIcon')!;
        assertTrue(isVisible(errorRefreshIcon));
        const errorRefreshRect = errorRefreshIcon.getBoundingClientRect();
        assertTrue(Math.abs(errorRefreshRect.width - 16) < 0.1);
        assertTrue(Math.abs(errorRefreshRect.height - 16) < 0.1);
        assertTrue(isVisible(emptyModule.$.seeSampleTodosLink));
        assertFalse(emptyModule.$.refreshButton.disabled);
        assertEquals(
            emptyModule.$.refreshButton, emptyModule.shadowRoot.activeElement);
        await assertAnnounced(emptyErrorAnnounced, ['Failed to update to-dos']);

        // Clicking the error card's Refresh button triggers generateTasks and
        // restores focus to it when generation fails again.
        const cardRetryGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', cardRetryGen.promise);
        emptyModule.$.errorStateRefreshButton.focus();
        emptyModule.$.errorStateRefreshButton.click();
        await microtasksFinished();
        assertTrue(isVisible(emptyModule.$.generatingCard));
        assertTrue(emptyModule.$.errorStateRefreshButton.disabled);
        cardRetryGen.resolve({success: false});
        await microtasksFinished();
        assertTrue(isVisible(emptyModule.$.errorStateCard));
        assertFalse(emptyModule.$.errorStateRefreshButton.disabled);
        assertEquals(
            emptyModule.$.errorStateRefreshButton,
            emptyModule.shadowRoot.activeElement);

        // In-place refresh from the error card (when `lastGenerationTime` is
        // non-null) keeps `#errorStateCard` visible without flashing
        // `#emptyStateCard`, and restores focus to `#refreshButton` when
        // tasks load.
        await pushMetadata({
          hasError: true,
          lastGenerationTime: {internalValue: BigInt(1)},
        });
        const inPlaceRetryGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', inPlaceRetryGen.promise);
        emptyModule.$.errorStateRefreshButton.focus();
        emptyModule.$.errorStateRefreshButton.click();
        await pushMetadata({
          isGenerating: true,
          hasError: false,
          lastGenerationTime: {internalValue: BigInt(1)},
        });
        assertTrue(isVisible(emptyModule.$.errorStateCard));
        assertFalse(isVisible(emptyModule.$.emptyStateCard));
        assertFalse(isVisible(emptyModule.$.errorStatus));
        assertTrue(emptyModule.$.errorStateRefreshButton.disabled);
        inPlaceRetryGen.resolve({success: true});
        await pushTasks([createTask({id: 'recovered-1'})]);
        await pushMetadata({
          isGenerating: false,
          hasError: false,
          lastGenerationTime: {internalValue: BigInt(2)},
        });
        assertTrue(isVisible(emptyModule.$.taskList));
        assertFalse(isVisible(emptyModule.$.errorStateCard));
        assertEquals(
            emptyModule.$.refreshButton, emptyModule.shadowRoot.activeElement);

        // In-place refresh from the error card resolving to 0 tasks with no
        // error transitions to `#emptyStateCard` and restores focus to
        // `#refreshButton`.
        await pushTasks([]);
        await pushMetadata({
          hasError: true,
          lastGenerationTime: {internalValue: BigInt(1)},
        });
        const zeroTaskRetryGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', zeroTaskRetryGen.promise);
        emptyModule.$.errorStateRefreshButton.focus();
        emptyModule.$.errorStateRefreshButton.click();
        await pushMetadata({
          isGenerating: true,
          hasError: false,
          lastGenerationTime: {internalValue: BigInt(1)},
        });
        assertTrue(isVisible(emptyModule.$.errorStateCard));
        assertFalse(isVisible(emptyModule.$.emptyStateCard));
        zeroTaskRetryGen.resolve({success: true});
        await pushMetadata({
          isGenerating: false,
          hasError: false,
          lastGenerationTime: {internalValue: BigInt(2)},
        });
        assertTrue(isVisible(emptyModule.$.emptyStateCard));
        assertFalse(isVisible(emptyModule.$.errorStateCard));
        assertEquals(
            emptyModule.$.refreshButton, emptyModule.shadowRoot.activeElement);
      });

  test('renders structured action labels and autobrowse gating', async () => {
    const firstBatch: LaunchpadTask[] = [
      createTask({
        id: 'human-custom',
        title: 'Register Breville espresso machine recall',
        description:
            'Model 1G2G heating element recall, qualifies for free replacement',
        score: 0.9,
        actions: [createHumanAction(
            'https://example.com/recall', '  Register now  ')],
      }),
      createTask({
        id: 'human-default',
        title: 'Pay electricity bill',
        description: 'Due Friday',
        score: 0.8,
        actions: [createHumanAction('https://example.com/bill', '   ')],
      }),
      createTask({
        id: 'refs-single',
        title: 'Review single email',
        score: 0.7,
        actions: [createViewReferencesAction([
          createGmailRef('https://mail.google.com/mail/u/0/#inbox/1'),
          createHistoryRef('chrome://settings'),
        ])],
      }),
    ];
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: firstBatch,
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();

    let items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(3, items.length);
    const firstExpectedLabels = ['Register now', 'Open tab', 'Open tab'];
    for (let i = 0; i < items.length; i++) {
      const item = items[i]!;
      assertTrue(isVisible(item.$.taskActions));
      assertTrue(isVisible(item.$.ctaButton));
      assertEquals(firstExpectedLabels[i], item.$.ctaButton.textContent.trim());
      assertEquals(firstExpectedLabels[i], item.$.ctaButton.title);
      assertEquals(null, item.shadowRoot.querySelector('#autoBrowseButton'));
    }

    const secondBatch: LaunchpadTask[] = [
      createTask({
        id: 'refs-multi',
        title: 'Plan trip',
        score: 0.9,
        actions: [createViewReferencesAction([
          createGmailRef('https://mail.google.com/mail/u/0/#inbox/2'),
          createHistoryRef('https://example.com/hotels'),
          createHistoryRef('javascript:alert(1)'),
        ])],
      }),
      createTask({
        id: 'refs-custom',
        title: 'Review sources',
        score: 0.8,
        actions: [createViewReferencesAction(
            [
              createHistoryRef('https://example.com/a'),
              createHistoryRef('https://example.com/b'),
            ],
            'Open sources')],
      }),
      createTask({
        id: 'browser-task',
        title: 'Book apartment tour',
        score: 0.7,
        actions: [createBrowserTaskAction(
            'https://example.com/tour', 'Book an apartment tour', '')],
      }),
    ];
    await pushTasks(secondBatch);

    items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(3, items.length);
    const secondExpectedLabels = ['Open tabs', 'Open sources', 'Open tab'];
    for (let i = 0; i < items.length; i++) {
      const item = items[i]!;
      assertTrue(isVisible(item.$.taskActions));
      assertTrue(isVisible(item.$.ctaButton));
      assertEquals(
          secondExpectedLabels[i], item.$.ctaButton.textContent.trim());
      assertEquals(secondExpectedLabels[i], item.$.ctaButton.title);
      // With launchpadCanActOnWeb=false, autobrowse is hidden for all actions.
      assertEquals(null, item.shadowRoot.querySelector('#autoBrowseButton'));
    }

    // With launchpadCanActOnWeb=true, only BrowserTaskAction shows autobrowse.
    loadTimeData.overrideValues({launchpadCanActOnWeb: true});
    const updatedTasks: LaunchpadTask[] = [
      createTask({
        id: 'human-with-ab-enabled',
        title: 'Pay bill',
        score: 0.9,
        actions: [createHumanAction('https://example.com/bill', 'Pay')],
      }),
      createTask({
        id: 'browser-with-ab-enabled',
        title: 'Book apartment tour',
        score: 0.8,
        actions: [createBrowserTaskAction(
            'https://example.com/tour', 'Book an apartment tour', 'Book')],
      }),
    ];
    await pushTasks(updatedTasks);

    const updatedItems = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(2, updatedItems.length);
    assertEquals(
        null, updatedItems[0]!.shadowRoot.querySelector('#autoBrowseButton'));
    assertTrue(isVisible(
        updatedItems[1]!.shadowRoot.querySelector('#autoBrowseButton')));
    assertEquals('Book', updatedItems[1]!.$.ctaButton.textContent.trim());
  });

  test('invokes HumanAction via WindowProxy and fires usage', async () => {
    const tasks: LaunchpadTask[] = [
      createTask({
        id: 'human-click',
        title: 'Register espresso machine recall',
        actions:
            [createHumanAction('https://example.com/recall', 'Register now')],
      }),
    ];
    handler.setResultFor('getTasks', Promise.resolve({
      tasks,
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();

    const item =
        module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;
    const usageFired = eventToPromise('usage', module);
    item.$.ctaButton.click();
    await usageFired;

    assertEquals(1, windowProxy.getCallCount('open'));
    assertEquals('https://example.com/recall', windowProxy.getArgs('open')[0]);
  });

  test(
      'invokes ViewReferencesAction directly for one URL and via ' +
          'openUrlsInTabGroup with fallback for multiple URLs',
      async () => {
        const tasks: LaunchpadTask[] = [
          createTask({
            id: 'refs-single',
            title: 'Review single email',
            score: 0.9,
            actions: [createViewReferencesAction([
              createGmailRef('https://mail.google.com/mail/u/0/#inbox/1'),
              createHistoryRef('https://mail.google.com/mail/u/0/#inbox/1'),
              createHistoryRef('chrome://settings'),
            ])],
          }),
          createTask({
            id: 'refs-multi',
            title: 'Plan trip',
            score: 0.8,
            actions: [createViewReferencesAction([
              createGmailRef('https://mail.google.com/mail/u/0/#inbox/2'),
              createHistoryRef('https://example.com/hotels'),
              createHistoryRef('https://example.com/hotels'),
              createHistoryRef('javascript:alert(1)'),
            ])],
          }),
          createTask({
            id: 'refs-empty-title',
            title: '   ',
            score: 0.7,
            actions: [createViewReferencesAction([
              createHistoryRef('https://example.com/a'),
              createHistoryRef('https://example.com/b'),
            ])],
          }),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();

        const items = module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item');

        // A single valid web reference opens directly without creating a tab
        // group.
        const singleUsageFired = eventToPromise('usage', module);
        items[0]!.$.ctaButton.click();
        await singleUsageFired;
        assertEquals(0, handler.getCallCount('openUrlsInTabGroup'));
        assertEquals(1, windowProxy.getCallCount('open'));
        assertEquals(
            'https://mail.google.com/mail/u/0/#inbox/1',
            windowProxy.getArgs('open')[0]);

        windowProxy.resetResolver('open');
        // In-flight openUrlsInTabGroup disables CTA button and blocks duplicate
        // clicks until it resolves.
        const openTabsResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('openUrlsInTabGroup', openTabsResolver.promise);
        const usageFired = eventToPromise('usage', module);
        items[1]!.$.ctaButton.click();
        await usageFired;

        const [groupLabel, urls] =
            await handler.whenCalled('openUrlsInTabGroup');
        assertEquals('Plan trip', groupLabel);
        assertDeepEquals(
            [
              'https://mail.google.com/mail/u/0/#inbox/2',
              'https://example.com/hotels',
            ],
            urls);
        assertEquals(0, windowProxy.getCallCount('open'));
        await microtasksFinished();
        assertTrue(items[1]!.$.ctaButton.disabled);

        items[1]!.$.ctaButton.click();
        await microtasksFinished();
        assertEquals(1, handler.getCallCount('openUrlsInTabGroup'));

        openTabsResolver.resolve({success: true});
        await microtasksFinished();
        assertFalse(items[1]!.$.ctaButton.disabled);

        // Blank task title falls back to 'Related Tabs' group label.
        handler.resetResolver('openUrlsInTabGroup');
        handler.setResultFor(
            'openUrlsInTabGroup', Promise.resolve({success: true}));
        items[2]!.$.ctaButton.click();
        const [fallbackLabel] = await handler.whenCalled('openUrlsInTabGroup');
        assertEquals('Related Tabs', fallbackLabel);

        // When openUrlsInTabGroup returns false, falls back to individual tabs
        // capped at MAX_URLS_TO_OPEN_IN_TAB_GROUP.
        const manyRefs: LaunchpadSourceReference[] = [];
        for (let i = 0; i < MAX_URLS_TO_OPEN_IN_TAB_GROUP + 3; i++) {
          manyRefs.push(createHistoryRef(`https://example.com/page-${i}`));
        }
        const manyTasks: LaunchpadTask[] = [
          createTask({
            id: 'refs-many',
            title: 'Many tabs',
            actions: [createViewReferencesAction(manyRefs)],
          }),
        ];
        await pushTasks(manyTasks);

        handler.resetResolver('openUrlsInTabGroup');
        handler.setResultFor(
            'openUrlsInTabGroup', Promise.resolve({success: false}));
        const fallbackItem = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;
        fallbackItem.$.ctaButton.click();
        await handler.whenCalled('openUrlsInTabGroup');
        await microtasksFinished();

        assertEquals(
            MAX_URLS_TO_OPEN_IN_TAB_GROUP, windowProxy.getCallCount('open'));
        assertEquals(
            'https://example.com/page-0', windowProxy.getArgs('open')[0]);
        assertEquals(
            `https://example.com/page-${MAX_URLS_TO_OPEN_IN_TAB_GROUP - 1}`,
            windowProxy.getArgs('open')[MAX_URLS_TO_OPEN_IN_TAB_GROUP - 1]);
      });

  test('invokes BrowserTaskAction CTA and runTask', async () => {
    loadTimeData.overrideValues({launchpadCanActOnWeb: true});
    const tasks: LaunchpadTask[] = [
      createTask({
        id: 'ab-1',
        title: 'Book apartment tour',
        actions: [createBrowserTaskAction(
            'https://example.com/tour',
            'Book an apartment tour at https://example.com/tour', 'Book')],
      }),
    ];
    handler.setResultFor('getTasks', Promise.resolve({
      tasks,
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();

    const item =
        module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;
    const ctaUsageFired = eventToPromise('usage', module);
    item.$.ctaButton.click();
    await ctaUsageFired;
    assertEquals(1, windowProxy.getCallCount('open'));
    assertEquals('https://example.com/tour', windowProxy.getArgs('open')[0]);

    const autoBrowseButton =
        item.shadowRoot.querySelector<CrButtonElement>('#autoBrowseButton')!;
    assertFalse(autoBrowseButton.disabled);

    // Disabled while parent widget is refreshing (isRefreshing=true).
    await pushMetadata({isGenerating: true});
    assertTrue(autoBrowseButton.disabled);
    autoBrowseButton.click();
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('runTask'));

    await pushMetadata({isGenerating: false});
    assertFalse(autoBrowseButton.disabled);

    // In-flight runTask invocation disables button and blocks duplicate clicks
    // until it resolves.
    const runTaskResolver = new PromiseResolver<{success: boolean}>();
    handler.setResultFor('runTask', runTaskResolver.promise);
    const abUsageFired = eventToPromise('usage', module);
    autoBrowseButton.click();
    await abUsageFired;
    const prompt = await handler.whenCalled('runTask');
    assertEquals('Book an apartment tour at https://example.com/tour', prompt);
    await microtasksFinished();
    assertTrue(autoBrowseButton.disabled);

    autoBrowseButton.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('runTask'));

    runTaskResolver.resolve({success: true});
    await microtasksFinished();
    assertFalse(autoBrowseButton.disabled);

    handler.resetResolver('runTask');
    handler.setResultFor('runTask', Promise.resolve({success: true}));
    autoBrowseButton.click();
    assertEquals(
        'Book an apartment tour at https://example.com/tour',
        await handler.whenCalled('runTask'));
    assertEquals(1, handler.getCallCount('runTask'));
  });

  test('hides taskActions when actions are empty or invalid', async () => {
    loadTimeData.overrideValues({launchpadCanActOnWeb: true});
    const firstBatch: LaunchpadTask[] = [
      createTask({id: 'empty', title: 'No actions', score: 0.9, actions: []}),
      createTask({
        id: 'bad-human',
        title: 'Bad human URL',
        score: 0.8,
        actions: [createHumanAction('javascript:alert(1)', 'Click')],
      }),
      createTask({
        id: 'bad-refs',
        title: 'Bad refs',
        score: 0.7,
        actions: [createViewReferencesAction([
          createHistoryRef('chrome://settings'),
        ])],
      }),
    ];
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: firstBatch,
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();

    let items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(3, items.length);
    for (const item of items) {
      assertFalse(isVisible(item.$.taskActions));
      assertEquals(null, item.shadowRoot.querySelector('#autoBrowseButton'));
      assertFalse(isVisible(item.$.ctaButton));
    }

    const secondBatch: LaunchpadTask[] = [
      createTask({
        id: 'empty-prompt',
        title: 'Empty browser task prompt',
        score: 0.9,
        actions:
            [createBrowserTaskAction('https://example.com/ok', '   ', 'Run')],
      }),
      createTask({
        id: 'bad-ab-url',
        title: 'Bad browser task URL',
        score: 0.8,
        actions:
            [createBrowserTaskAction('file:///etc/passwd', 'Run task', 'Run')],
      }),
    ];
    await pushTasks(secondBatch);

    items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(2, items.length);
    for (const item of items) {
      assertFalse(isVisible(item.$.taskActions));
      assertEquals(null, item.shadowRoot.querySelector('#autoBrowseButton'));
      assertFalse(isVisible(item.$.ctaButton));
    }
  });

  test('preserves special characters in task title aria-labels', async () => {
    loadTimeData.overrideValues({launchpadCanActOnWeb: true});
    const title = '<CLOH< Check in & confirm';
    const tasks: LaunchpadTask[] = [
      createTask({
        id: '6',
        title,
        description: 'Details',
        actions: [createBrowserTaskAction(
            'https://example.com/open', 'Check in & confirm', 'Open')],
      }),
    ];
    handler.setResultFor('getTasks', Promise.resolve({
      tasks,
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();

    const item =
        module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;
    const autoBrowseButton =
        item.shadowRoot.querySelector<HTMLElement>('#autoBrowseButton')!;
    assertEquals(
        `Mark ${title} as complete`,
        item.$.completeButton.getAttribute('aria-label'));
    assertEquals(
        `Complete ${title} agentically`,
        autoBrowseButton.getAttribute('aria-label'));
    assertEquals(
        `More actions for ${title}`,
        item.$.moreActionsButton.getAttribute('aria-label'));
  });

  test(
      'completes and dismisses tasks via updateTaskStatus and updates list',
      async () => {
        const task1 = createTask({id: 'task-1', title: 'Task 1', score: 0.9});
        const task2 = createTask({id: 'task-2', title: 'Task 2', score: 0.8});
        const task3 = createTask({id: 'task-3', title: 'Task 3', score: 0.7});
        const task4 = createTask({id: 'task-4', title: 'Task 4', score: 0.6});
        const tasks: LaunchpadTask[] = [task1, task2, task3, task4];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();

        assertEquals(
            'Here are 3 of 4 to-dos to focus on',
            normalizeText(module.$.greeting));
        let items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item'));
        assertDeepEquals(
            ['Task 1', 'Task 2', 'Task 3'],
            items.map(el => el.$.title.textContent.trim()));

        // Clicking completeButton fires usage and calls updateTaskStatus.
        const completeUsageFired = eventToPromise('usage', module);
        items[0]!.$.completeButton.click();
        await completeUsageFired;
        assertDeepEquals(
            ['task-1', LaunchpadTaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();

        const afterCompleteTasks: LaunchpadTask[] = [
          {...task1, status: LaunchpadTaskStatus.kCompleted},
          task2,
          task3,
          task4,
        ];
        await pushTasks(afterCompleteTasks);

        assertEquals(
            'You have 3 to-dos to focus on', normalizeText(module.$.greeting));
        items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item'));
        assertDeepEquals(
            ['Task 2', 'Task 3', 'Task 4'],
            items.map(el => el.$.title.textContent.trim()));

        // Opening moreActionsButton menu and clicking dismissButton closes the
        // menu, fires usage, and calls updateTaskStatus with kDismissed.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        const task2Item = items[0]!;
        assertEquals(
            'menu',
            task2Item.$.moreActionsButton.getAttribute('aria-haspopup'));
        assertEquals(
            'false',
            task2Item.$.moreActionsButton.getAttribute('aria-expanded'));
        assertFalse(task2Item.$.menu.open);
        task2Item.$.moreActionsButton.click();
        await microtasksFinished();
        assertTrue(task2Item.$.menu.open);
        assertEquals(
            'true',
            task2Item.$.moreActionsButton.getAttribute('aria-expanded'));
        assertEquals('Dismiss', task2Item.$.dismissButton.textContent.trim());

        const dismissUsageFired = eventToPromise('usage', module);
        task2Item.$.dismissButton.click();
        await dismissUsageFired;
        assertDeepEquals(
            ['task-2', LaunchpadTaskStatus.kDismissed],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();
        assertFalse(task2Item.$.menu.open);
        assertEquals(
            'false',
            task2Item.$.moreActionsButton.getAttribute('aria-expanded'));
        assertFalse(task2Item.$.taskCard.classList.contains('completing'));
        assertEquals(
            'launchpad:radio-button-unchecked',
            task2Item.$.completeButton.ironIcon);

        // Removing all remaining active tasks transitions to empty state.
        const allResolvedTasks: LaunchpadTask[] = [
          {...task1, status: LaunchpadTaskStatus.kCompleted},
          {...task2, status: LaunchpadTaskStatus.kDismissed},
          {...task3, status: LaunchpadTaskStatus.kCompleted},
          {...task4, status: LaunchpadTaskStatus.kDismissed},
        ];
        await pushTasks(allResolvedTasks);

        assertFalse(isVisible(module.$.greeting));
        assertTrue(isVisible(module.$.emptyStateCard));
        assertFalse(isVisible(module.$.taskList));
      });

  test(
      'disables status controls while updateTaskStatus is in flight',
      async () => {
        loadTimeData.overrideValues({launchpadCanActOnWeb: true});
        const tasks: LaunchpadTask[] = [
          createTask({
            id: 'task-inflight',
            title: 'Inflight Task',
            actions: [createBrowserTaskAction(
                'https://example.com/act', 'Act on page', 'Open')],
          }),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();

        const item = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;
        const autoBrowseButton = item.shadowRoot.querySelector<CrButtonElement>(
            '#autoBrowseButton')!;

        const resolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', resolver.promise);

        item.$.completeButton.click();
        // Rapid clicks before Lit flushes `disabled` exercise the synchronous
        // `isUpdatingStatus_` guards and must not open the menu or issue RPCs.
        item.$.completeButton.click();
        item.$.moreActionsButton.click();
        item.$.dismissButton.click();
        await microtasksFinished();

        assertTrue(item.$.taskCard.classList.contains('completing'));
        assertEquals('cr:check-circle', item.$.completeButton.ironIcon);
        assertFalse(item.$.menu.open);
        assertEquals(
            'false', item.$.moreActionsButton.getAttribute('aria-expanded'));
        assertEquals(1, handler.getCallCount('updateTaskStatus'));
        assertTrue(item.$.completeButton.disabled);
        assertTrue(item.$.moreActionsButton.disabled);
        assertTrue(item.$.dismissButton.disabled);
        assertFalse(item.$.ctaButton.disabled);
        assertFalse(autoBrowseButton.disabled);

        resolver.resolve({success: false});
        await microtasksFinished();

        assertFalse(item.$.taskCard.classList.contains('completing'));
        assertEquals(
            'launchpad:radio-button-unchecked', item.$.completeButton.ironIcon);
        assertFalse(item.$.completeButton.disabled);
        assertFalse(item.$.moreActionsButton.disabled);
        assertFalse(item.$.dismissButton.disabled);

        // Programmatic complete click while the menu is open closes the menu
        // and updates aria-expanded; rejected RPC also re-enables controls.
        item.$.moreActionsButton.click();
        await microtasksFinished();
        assertTrue(item.$.menu.open);
        assertEquals(
            'true', item.$.moreActionsButton.getAttribute('aria-expanded'));

        const rejectResolver = new PromiseResolver<{success: boolean}>();
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor('updateTaskStatus', rejectResolver.promise);
        item.$.completeButton.click();
        await microtasksFinished();
        assertTrue(item.$.taskCard.classList.contains('completing'));
        assertFalse(item.$.menu.open);
        assertEquals(
            'false', item.$.moreActionsButton.getAttribute('aria-expanded'));
        assertTrue(item.$.completeButton.disabled);

        rejectResolver.reject(new Error('rpc error'));
        await microtasksFinished();
        assertFalse(item.$.taskCard.classList.contains('completing'));
        assertEquals(
            'launchpad:radio-button-unchecked', item.$.completeButton.ironIcon);
        assertFalse(item.$.completeButton.disabled);
        assertFalse(item.$.moreActionsButton.disabled);
        assertFalse(item.$.dismissButton.disabled);
      });

  test(
      'disables status controls while refreshing and guards empty task id',
      async () => {
        const tasks: LaunchpadTask[] = [
          createTask({id: 'task-guarded', title: 'Guarded Task'}),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();

        const item = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;

        // Closing the menu directly (e.g. Escape / backdrop) syncs
        // aria-expanded via the menu's `close` event.
        item.$.moreActionsButton.click();
        await microtasksFinished();
        assertTrue(item.$.menu.open);
        assertEquals(
            'true', item.$.moreActionsButton.getAttribute('aria-expanded'));

        const menuClosed = eventToPromise('close', item.$.menu);
        item.$.menu.close();
        await menuClosed;
        await microtasksFinished();
        assertFalse(item.$.menu.open);
        assertEquals(
            'false', item.$.moreActionsButton.getAttribute('aria-expanded'));

        // Reopening before the queued `close` event fires keeps the menu open
        // and `aria-expanded` synced with `menu.open`; starting an in-place
        // refresh leaves status controls enabled.
        item.$.moreActionsButton.click();
        await microtasksFinished();
        assertTrue(item.$.menu.open);
        const staleMenuClosed = eventToPromise('close', item.$.menu);
        item.$.menu.close();
        item.$.moreActionsButton.click();
        await staleMenuClosed;
        await microtasksFinished();
        assertTrue(item.$.menu.open);
        assertEquals(
            'true', item.$.moreActionsButton.getAttribute('aria-expanded'));

        await pushMetadata({isGenerating: true});
        assertFalse(item.$.completeButton.disabled);
        assertFalse(item.$.moreActionsButton.disabled);
        assertFalse(item.$.dismissButton.disabled);
        item.$.menu.close();
        await microtasksFinished();

        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        item.$.completeButton.click();
        const [taskId, status] = await handler.whenCalled('updateTaskStatus');
        assertEquals(tasks[0]!.id, taskId);
        assertEquals(LaunchpadTaskStatus.kCompleted, status);
        handler.resetResolver('updateTaskStatus');

        // Empty task ID skips updateTaskStatus RPC.
        item.isRefreshing = false;
        item.task = {...tasks[0]!, id: ''};
        await microtasksFinished();
        item.$.completeButton.click();
        item.$.dismissButton.click();
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('updateTaskStatus'));
      });

  test(
      'closes menu and guards in-flight status updates on disconnect or ' +
          'task reassignment',
      async () => {
        const task1 = createTask({id: 'task-1', title: 'Task 1', score: 0.9});
        const task2 = createTask({id: 'task-2', title: 'Task 2', score: 0.8});
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [task1, task2],
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();

        // Removing a task via backend push while its menu is open closes the
        // menu on disconnect.
        const initialItems =
            Array.from(module.$.taskList.shadowRoot.querySelectorAll(
                'ntp-launchpad-task-item'));
        const removedItem = initialItems[0]!;
        removedItem.$.moreActionsButton.click();
        await microtasksFinished();
        assertTrue(removedItem.$.menu.open);

        await pushTasks([task2]);
        assertFalse(removedItem.isConnected);
        assertFalse(removedItem.$.menu.open);

        // Reassigning `task` to a different ID closes any open menu and
        // invalidates any in-flight update so its completion cannot clear a
        // newer update's lock.
        const item = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;
        item.$.moreActionsButton.click();
        await microtasksFinished();
        assertTrue(item.$.menu.open);
        assertEquals(
            'true', item.$.moreActionsButton.getAttribute('aria-expanded'));

        item.task = createTask({id: 'task-3', title: 'Task 3'});
        await microtasksFinished();
        assertFalse(item.$.menu.open);
        assertEquals(
            'false', item.$.moreActionsButton.getAttribute('aria-expanded'));

        const staleTaskResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', staleTaskResolver.promise);
        item.$.completeButton.click();
        await microtasksFinished();
        assertTrue(item.$.completeButton.disabled);

        item.task = createTask({id: 'task-4', title: 'Task 4'});
        await microtasksFinished();
        assertFalse(item.$.completeButton.disabled);
        assertFalse(item.$.taskCard.classList.contains('completing'));
        assertEquals(
            'launchpad:radio-button-unchecked', item.$.completeButton.ironIcon);

        const freshTaskResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', freshTaskResolver.promise);
        item.$.completeButton.click();
        await microtasksFinished();
        assertTrue(item.$.completeButton.disabled);
        assertTrue(item.$.taskCard.classList.contains('completing'));

        staleTaskResolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(item.$.completeButton.disabled);

        freshTaskResolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(item.$.taskCard.classList.contains('completing'));
        assertEquals('cr:check-circle', item.$.completeButton.ironIcon);
        assertTrue(item.$.completeButton.disabled);
        assertTrue(item.$.moreActionsButton.disabled);
        assertTrue(item.$.dismissButton.disabled);

        // Reassigning task ID resets `isCompleting_` and re-enables controls.
        item.task = createTask({id: 'task-5', title: 'Task 5'});
        await microtasksFinished();
        assertFalse(item.$.taskCard.classList.contains('completing'));
        assertEquals(
            'launchpad:radio-button-unchecked', item.$.completeButton.ironIcon);
        assertFalse(item.$.completeButton.disabled);

        // Disconnecting and reconnecting resets the lock and `isCompleting_`
        // and ignores stale completions from before disconnect.
        const disconnectResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', disconnectResolver.promise);
        item.$.completeButton.click();
        await microtasksFinished();
        assertTrue(item.$.completeButton.disabled);
        assertTrue(item.$.taskCard.classList.contains('completing'));

        const parent = item.parentElement!;
        const nextSibling = item.nextSibling;
        parent.removeChild(item);
        parent.insertBefore(item, nextSibling);
        await microtasksFinished();
        assertFalse(item.$.completeButton.disabled);
        assertFalse(item.$.taskCard.classList.contains('completing'));
        assertEquals(
            'launchpad:radio-button-unchecked', item.$.completeButton.ironIcon);

        const reconnectedResolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('updateTaskStatus', reconnectedResolver.promise);
        item.$.completeButton.click();
        await microtasksFinished();
        assertTrue(item.$.completeButton.disabled);

        disconnectResolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(item.$.completeButton.disabled);

        reconnectedResolver.resolve({success: true});
        await microtasksFinished();
        assertTrue(item.$.completeButton.disabled);
        assertTrue(item.$.taskCard.classList.contains('completing'));
      });

  test(
      'adapts task card layout and reading flow across responsive widths',
      async () => {
        loadTimeData.overrideValues({launchpadCanActOnWeb: true});
        const tasks: LaunchpadTask[] = [
          createTask({
            id: '7',
            title: 'Book Grandview Complex apartment tour on Zillow',
            description: '2BR/2BA matches your saved filters, Fri 2:00 PM open',
            score: 0.9,
            actions: [createBrowserTaskAction(
                'https://example.com/zillow', 'Book apartment tour',
                'A very long localized call to action label that must ' +
                    'truncate')],
          }),
          createTask({
            id: '8',
            title: 'Check in for your flight from LAX-OGG',
            description: 'Qatar Airways QR 572, confirmation ABJE48',
            score: 0.8,
            actions: [createBrowserTaskAction(
                'https://example.com/flight', 'Check in for flight',
                'Another long localized call to action label that truncates')],
          }),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();

        const items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item'));
        assertEquals(tasks.length, items.length);

        const initialAutoBrowseButtons = items.map(item => {
          return item.shadowRoot.querySelector<HTMLElement>(
              '#autoBrowseButton')!;
        });
        const initialMoreButtons = items.map(item => item.$.moreActionsButton);

        // Wide NTP width (728px): horizontal flex layout with 180px CTA cap.
        module.style.width = '728px';
        const wideCtaWidths: number[] = [];
        for (let i = 0; i < items.length; i++) {
          const item = items[i]!;
          const autoBrowseButton = initialAutoBrowseButtons[i]!;
          const cardStyle = getComputedStyle(item.$.taskCard);
          assertEquals('flex', cardStyle.display);
          assertEquals('normal', cardStyle.getPropertyValue('reading-flow'));
          assertEquals(
              'normal',
              getComputedStyle(item.$.taskActions)
                  .getPropertyValue('reading-flow'));
          assertEquals('0', getComputedStyle(autoBrowseButton).order);
          const wideCardRect = item.$.taskCard.getBoundingClientRect();
          const wideAutoBrowseRect = autoBrowseButton.getBoundingClientRect();
          const wideCtaRect = item.$.ctaButton.getBoundingClientRect();
          const wideMoreRect = item.$.moreActionsButton.getBoundingClientRect();
          assertTrue(wideAutoBrowseRect.right <= wideCtaRect.left + 1);
          assertTrue(wideMoreRect.left >= wideCtaRect.right - 1);
          assertTrue(wideMoreRect.right <= wideCardRect.right + 1);
          wideCtaWidths.push(wideCtaRect.width);
        }

        // 2-column widths including lower boundary (608px, 460px): horizontal
        // flex layout with tighter 140px CTA cap than 728px wide.
        for (const width of ['608px', '460px']) {
          module.style.width = width;
          for (let i = 0; i < items.length; i++) {
            const item = items[i]!;
            const autoBrowseButton = initialAutoBrowseButtons[i]!;
            const cardStyle = getComputedStyle(item.$.taskCard);
            assertEquals('flex', cardStyle.display);
            assertEquals('normal', cardStyle.getPropertyValue('reading-flow'));
            assertEquals(
                'normal',
                getComputedStyle(item.$.taskActions)
                    .getPropertyValue('reading-flow'));
            assertEquals('0', getComputedStyle(autoBrowseButton).order);
            const twoColCardRect = item.$.taskCard.getBoundingClientRect();
            const twoColAutoBrowseRect =
                autoBrowseButton.getBoundingClientRect();
            const twoColCtaRect = item.$.ctaButton.getBoundingClientRect();
            const twoColMoreRect =
                item.$.moreActionsButton.getBoundingClientRect();
            assertTrue(twoColAutoBrowseRect.right <= twoColCtaRect.left + 1);
            assertLT(twoColCtaRect.width, wideCtaWidths[i]!);
            assertTrue(twoColMoreRect.right <= twoColCardRect.right + 1);
          }
        }

        // 1-column widths including upper boundary (459px, medium 360px,
        // narrow 312px): stacked grid with reading-flow matching visual order.
        for (const width of ['459px', '360px', '312px']) {
          module.style.width = width;
          for (let i = 0; i < items.length; i++) {
            const item = items[i]!;
            const autoBrowseButton = initialAutoBrowseButtons[i]!;
            const cardStyle = getComputedStyle(item.$.taskCard);
            assertEquals('grid', cardStyle.display);
            assertEquals(
                'grid-rows', cardStyle.getPropertyValue('reading-flow'));
            assertEquals(
                'flex-visual',
                getComputedStyle(item.$.taskActions)
                    .getPropertyValue('reading-flow'));
            assertEquals('1', getComputedStyle(autoBrowseButton).order);
            const cardRect = item.$.taskCard.getBoundingClientRect();
            const completeRect = item.$.completeButton.getBoundingClientRect();
            const titleRect = item.$.title.getBoundingClientRect();
            const ctaRect = item.$.ctaButton.getBoundingClientRect();
            const autoBrowseRect = autoBrowseButton.getBoundingClientRect();
            const moreRect = item.$.moreActionsButton.getBoundingClientRect();

            assertTrue(moreRect.top < titleRect.top);
            assertTrue(moreRect.left >= completeRect.right - 1);
            assertTrue(titleRect.top >= completeRect.bottom - 1);
            assertTrue(ctaRect.top >= titleRect.bottom - 1);
            assertTrue(ctaRect.right <= autoBrowseRect.left + 1);
            assertTrue(autoBrowseRect.right <= cardRect.right + 1);
            assertTrue(moreRect.right <= cardRect.right + 1);
          }
        }

        // Expanding back above the compact threshold restores flex layout while
        // keeping the same button elements mounted.
        module.style.width = '728px';
        for (let i = 0; i < items.length; i++) {
          const item = items[i]!;
          assertEquals(
              initialAutoBrowseButtons[i],
              item.shadowRoot.querySelector('#autoBrowseButton'));
          assertEquals(initialMoreButtons[i], item.$.moreActionsButton);
          const cardStyle = getComputedStyle(item.$.taskCard);
          assertEquals('flex', cardStyle.display);
          assertEquals('normal', cardStyle.getPropertyValue('reading-flow'));
          assertEquals(
              '0', getComputedStyle(initialAutoBrowseButtons[i]!).order);
        }
      });

  test(
      'fits tasks and footer inside 2+ col x 1 row widget-platform cells',
      async () => {
        loadTimeData.overrideValues({
          launchpadCanActOnWeb: true,
          userGivenName: 'Camille',
        });
        const tasks: LaunchpadTask[] = [
          createTask({
            id: '1',
            title: 'Book Grandview Complex apartment tour on Zillow',
            description: '2BR/2BA matches your saved filters, Fri 2:00 PM open',
            score: 0.9,
            actions: [createBrowserTaskAction(
                'https://example.com/zillow', 'Book apartment tour',
                'Schedule tour')],
          }),
          createTask({
            id: '2',
            title: 'Check in for your flight from LAX-OGG',
            description: 'Qatar Airways QR 572, confirmation ABJE48',
            score: 0.8,
            actions: [createBrowserTaskAction(
                'https://example.com/flight', 'Check in for flight',
                'Check-in')],
          }),
          createTask({
            id: '3',
            title: 'Reply to Sarah about Q3 design review notes',
            description: '2 unread messages in Gmail thread',
            score: 0.7,
            actions:
                [createHumanAction('https://example.com/mail', 'Open thread')],
          }),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));

        const host = document.createElement('div');
        host.setAttribute('widget-platform-enabled', '');
        host.style.boxSizing = 'border-box';
        host.style.display = 'flex';
        host.style.padding = '16px';
        host.style.setProperty('--cr-animations-disabled', '1');
        document.body.append(host);

        const module =
            await launchpadDescriptor.initialize(0) as LaunchpadWidgetElement;
        assertTrue(!!module);
        host.append(module);
        await microtasksFinished();

        assertEquals('size', getComputedStyle(module).containerType);
        const taskListContainer =
            module.$.taskList.shadowRoot.querySelector('#container')!;
        const taskListScroller = module.$.taskList.$.taskList;
        const seeMore = module.$.seeMore;
        const items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item'));
        assertEquals(3, items.length);
        const containerStyle = getComputedStyle(taskListContainer);
        assertEquals('hidden', containerStyle.overflow);
        assertEquals('13px', getComputedStyle(items[0]!.$.title).fontSize);
        assertEquals(
            '11px', getComputedStyle(items[0]!.$.description).fontSize);
        assertEquals('12px', getComputedStyle(items[0]!.$.ctaButton).fontSize);

        const setHostSize = async (width: number, height: number) => {
          host.style.width = `${width}px`;
          host.style.height = `${height}px`;
          await microtasksFinished();
        };

        // 2x1 (632x360), 3x1 (952x360), and 4x1 (1272x360) with wrapper
        // padding (inner height 328px): all 3 horizontal tasks + "See more"
        // fit within a single row with no vertical scrollbar.
        for (const width of [632, 952, 1272]) {
          await setHostSize(width, 360);
          const moduleRect = module.getBoundingClientRect();
          assertEquals('flex', getComputedStyle(items[0]!.$.taskCard).display);
          assertEquals('auto', getComputedStyle(taskListScroller).overflowY);
          assertTrue(module.scrollHeight <= module.clientHeight + 1);
          assertTrue(
              taskListScroller.scrollHeight <=
              taskListScroller.clientHeight + 1);
          assertTrue(isVisible(seeMore));
          assertTrue(
              seeMore.getBoundingClientRect().bottom <= moduleRect.bottom + 1);
          assertTrue(
              items[2]!.getBoundingClientRect().bottom <=
              taskListScroller.getBoundingClientRect().bottom + 1);
        }

        // Constrained height (e.g. 1-column stacked cards at 360x360):
        // taskList scrolls vertically while "See more" stays pinned inside
        // the module.
        await setHostSize(360, 360);
        assertTrue(
            taskListScroller.scrollHeight > taskListScroller.clientHeight);
        assertTrue(isVisible(seeMore));
        assertTrue(
            seeMore.getBoundingClientRect().bottom <=
            module.getBoundingClientRect().bottom + 1);

        // If error status appears alongside 3 tasks in 2x1, "See more" stays
        // pinned unclipped inside the widget.
        await setHostSize(632, 360);
        await pushMetadata({hasError: true});
        const errorModuleRect = module.getBoundingClientRect();
        assertTrue(isVisible(module.$.errorStatus));
        assertTrue(isVisible(seeMore));
        assertTrue(
            seeMore.getBoundingClientRect().bottom <=
            errorModuleRect.bottom + 1);

        // With fewer than 3 tasks in 2x1, the task card hugs the single task
        // while "See more" stays pinned at the bottom of the widget.
        await pushMetadata({hasError: false});
        await pushTasks([tasks[0]!]);
        const singleItem = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;
        const singleItemRect = singleItem.getBoundingClientRect();
        const containerRect = taskListContainer.getBoundingClientRect();
        const seeMoreRect = seeMore.getBoundingClientRect();
        assertTrue(containerRect.bottom - singleItemRect.bottom <= 2);
        assertTrue(seeMoreRect.top > singleItemRect.bottom);
        assertTrue(
            seeMoreRect.bottom <= module.getBoundingClientRect().bottom + 1);
      });

  test(
      'fits generating and empty states inside 2x1 widget-platform cell',
      async () => {
        loadTimeData.overrideValues({userGivenName: 'Camille'});
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [],
          metadata: createMetadata({isGenerating: true}),
        }));

        const host = document.createElement('div');
        host.setAttribute('widget-platform-enabled', '');
        host.style.boxSizing = 'border-box';
        host.style.display = 'flex';
        host.style.padding = '16px';
        host.style.width = '632px';
        host.style.height = '360px';
        host.style.setProperty('--cr-animations-disabled', '1');
        document.body.append(host);

        const module =
            await launchpadDescriptor.initialize(0) as LaunchpadWidgetElement;
        assertTrue(!!module);
        host.append(module);
        await microtasksFinished();

        const moduleRect = module.getBoundingClientRect();
        assertTrue(isVisible(module.$.generatingCard));
        assertTrue(
            module.$.generatingCard.getBoundingClientRect().bottom <=
            moduleRect.bottom + 1);
        assertTrue(
            module.$.generatingCard.scrollHeight <=
            module.$.generatingCard.clientHeight + 1);

        await pushMetadata({isGenerating: false});
        assertTrue(isVisible(module.$.emptyStateCard));
        assertTrue(
            module.$.emptyStateCard.getBoundingClientRect().bottom <=
            moduleRect.bottom + 1);
        assertTrue(
            module.$.emptyStateCard.scrollHeight <=
            module.$.emptyStateCard.clientHeight + 1);
      });

  test(
      'preserves natural height without block-size containment in classic NTP',
      async () => {
        const tasks: LaunchpadTask[] = [
          createTask({id: '1', title: 'Task 1', score: 0.9}),
          createTask({id: '2', title: 'Task 2', score: 0.8}),
          createTask({id: '3', title: 'Task 3', score: 0.7}),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));

        const host = document.createElement('div');
        host.style.width = '728px';
        host.style.height = 'fit-content';
        document.body.append(host);

        const module =
            await launchpadDescriptor.initialize(0) as LaunchpadWidgetElement;
        assertTrue(!!module);
        host.append(module);
        await microtasksFinished();

        assertEquals('inline-size', getComputedStyle(module).containerType);
        assertTrue(module.getBoundingClientRect().height > 276);
        const taskListScroller = module.$.taskList.$.taskList;
        assertEquals('visible', getComputedStyle(taskListScroller).overflowY);
      });

  test('hides give feedback link when URL is empty or invalid', async () => {
    for (const url
             of ['', '   ', 'http://example.com/form', 'javascript:alert(1)',
                 'not-a-url']) {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({launchpadFeedbackUrl: url});
      const module = await createLaunchpadWidget();
      assertTrue(isVisible(module.$.seeMore));
      assertFalse(isVisible(module.$.feedbackLink));
    }
  });

  test(
      'renders give feedback link in footer and adapts across widths',
      async () => {
        const feedbackUrl =
            'https://docs.google.com/forms/d/e/test-form/viewform';
        loadTimeData.overrideValues({
          launchpadFeedbackUrl: feedbackUrl,
          userGivenName: 'Camille',
        });
        const resolver = new PromiseResolver<{
          tasks: LaunchpadTask[],
          metadata: LaunchpadTasksGenerationMetadata,
        }>();
        handler.setResultFor('getTasks', resolver.promise);
        const module = await createLaunchpadWidget();

        // Hidden during initial load wait before body content is shown.
        assertFalse(isVisible(module.$.seeMore));
        assertFalse(isVisible(module.$.feedbackLink));

        // Footer shows "Give feedback" (without #seeMoreLink) during
        // full-card initial generation shimmer.
        resolver.resolve({
          tasks: [],
          metadata: createMetadata({isGenerating: true}),
        });
        await microtasksFinished();
        assertTrue(isVisible(module.$.seeMore));
        assertFalse(isVisible(module.$.seeMoreLink));
        assertTrue(isVisible(module.$.feedbackLink));

        // Visible in zero/empty state once generation finishes, aligned to the
        // inline-end in the footer alongside #seeMoreLink ("Open full page").
        await pushMetadata({isGenerating: false});
        assertTrue(isVisible(module.$.seeMore));
        assertTrue(isVisible(module.$.seeMoreLink));
        assertEquals('Open full page', normalizeText(module.$.seeMoreLink));
        assertTrue(isVisible(module.$.feedbackLink));
        module.style.width = '728px';
        await microtasksFinished();
        assertTrue(
            module.$.feedbackLink.getBoundingClientRect().left >
            module.$.seeMore.getBoundingClientRect().left + 100);
        assertEquals(feedbackUrl, module.$.feedbackLink.href);
        assertEquals('_blank', module.$.feedbackLink.target);
        assertEquals('noopener', module.$.feedbackLink.rel);
        assertEquals('Give feedback', normalizeText(module.$.feedbackLink));
        assertEquals(
            'Give feedback for Chrome Launchpad',
            module.$.feedbackLink.getAttribute('aria-label'));

        // Clicking fires `usage`.
        const usageFired = eventToPromise('usage', module);
        const listenerOptions: AddEventListenerOptions = {once: true};
        module.$.feedbackLink.addEventListener(
            'click', e => e.preventDefault(), listenerOptions);
        module.$.feedbackLink.click();
        await usageFired;

        // Remains visible in populated state and during in-place refresh.
        await pushTasks([createTask({id: '1', title: 'Task 1'})]);
        assertTrue(isVisible(module.$.seeMoreLink));
        assertTrue(isVisible(module.$.feedbackLink));
        await pushMetadata({
          isGenerating: true,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000),
        });
        assertTrue(isVisible(module.$.feedbackLink));
        await pushMetadata({
          isGenerating: false,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000),
        });

        // Placed inline at the end of the footer across widths.
        for (const width of ['728px', '460px', '360px', '312px']) {
          module.style.width = width;
          await microtasksFinished();
          assertEquals('row', getComputedStyle(module.$.seeMore).flexDirection);
          const seeMoreLinkRect = module.$.seeMoreLink.getBoundingClientRect();
          const feedbackRect = module.$.feedbackLink.getBoundingClientRect();
          assertTrue(feedbackRect.left >= seeMoreLinkRect.right - 1);
          assertTrue(
              feedbackRect.right <= module.getBoundingClientRect().right + 1);
        }
      });

  test(
      'fits give feedback link inside 2x1 widget-platform cell', async () => {
        const feedbackUrl =
            'https://docs.google.com/forms/d/e/test-form/viewform';
        loadTimeData.overrideValues({
          launchpadCanActOnWeb: true,
          launchpadFeedbackUrl: feedbackUrl,
          userGivenName: 'Camille',
        });
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [
            createTask({id: '1', title: 'Task 1', score: 0.9}),
            createTask({id: '2', title: 'Task 2', score: 0.8}),
            createTask({id: '3', title: 'Task 3', score: 0.7}),
          ],
          metadata: createMetadata(),
        }));

        const host = document.createElement('div');
        host.setAttribute('widget-platform-enabled', '');
        host.style.boxSizing = 'border-box';
        host.style.display = 'flex';
        host.style.padding = '16px';
        host.style.width = '632px';
        host.style.height = '360px';
        host.style.setProperty('--cr-animations-disabled', '1');
        document.body.append(host);

        const module =
            await launchpadDescriptor.initialize(0) as LaunchpadWidgetElement;
        assertTrue(!!module);
        host.append(module);
        await microtasksFinished();

        const moduleRect = module.getBoundingClientRect();
        const taskListScroller = module.$.taskList.$.taskList;
        const seeMore = module.$.seeMore;
        const seeMoreLinkRect = module.$.seeMoreLink.getBoundingClientRect();
        const feedbackRect = module.$.feedbackLink.getBoundingClientRect();
        assertTrue(isVisible(module.$.feedbackLink));
        assertTrue(feedbackRect.left >= seeMoreLinkRect.right - 1);
        assertTrue(module.scrollHeight <= module.clientHeight + 1);
        assertTrue(
            taskListScroller.scrollHeight <= taskListScroller.clientHeight + 1);
        assertTrue(
            seeMore.getBoundingClientRect().bottom <= moduleRect.bottom + 1);
      });

  test('clicking the disable button fires a disable module event', async () => {
    const module = await createLaunchpadWidget();

    const whenFired = eventToPromise('disable-module', module);
    const disableButton =
        module.$.moduleHeader.shadowRoot.querySelector<HTMLElement>('#disable');
    assertTrue(!!disableButton);
    disableButton.click();

    const event: DisableModuleEvent = await whenFired;
    assertEquals(
        loadTimeData.getStringF(
            'disableModuleToastMessage',
            loadTimeData.getString('modulesLaunchpadTitle')),
        event.detail.message);
  });

  test(
      'error state see sample to-dos renders disabled sample tasks',
      async () => {
        const module = await createLaunchpadWidget();
        await pushMetadata({hasError: true});
        assertTrue(isVisible(module.$.errorStateCard));
        assertTrue(isVisible(module.$.seeSampleTodosLink));
        assertEquals(
            'See sample to-dos', normalizeText(module.$.seeSampleTodosLink));
        assertFalse(isVisible(module.$.previewBadge));
        assertFalse(isVisible(module.$.taskList));

        const usageFired = eventToPromise('usage', module);
        module.$.seeSampleTodosLink.click();
        await usageFired;
        await microtasksFinished();

        assertFalse(isVisible(module.$.errorStateCard));
        assertFalse(isVisible(module.$.emptyStateCard));
        assertTrue(isVisible(module.$.previewBadge));
        assertEquals('PREVIEW', normalizeText(module.$.previewBadge));

        // Preview badge and header actions fit within 1-column widths without
        // overlapping or overflowing the module bounds.
        for (const width of ['459px', '360px', '312px']) {
          module.style.width = width;
          assertTrue(isVisible(module.$.previewBadge));
          assertTrue(isVisible(module.$.refreshButton));
          const moduleRect = module.getBoundingClientRect();
          const badgeRect = module.$.previewBadge.getBoundingClientRect();
          const actionsRect = module.$.headerActions.getBoundingClientRect();
          assertTrue(badgeRect.right <= actionsRect.left + 1);
          assertTrue(actionsRect.right <= moduleRect.right + 1);
        }
        module.style.width = '728px';
        assertTrue(isVisible(module.$.greetingRow));
        assertEquals(
            'Here’s what your to-dos could look like',
            normalizeText(module.$.greeting));
        assertTrue(isVisible(module.$.taskList));
        assertTrue(isVisible(module.$.seeMore));
        assertTrue(isVisible(module.$.sampleBackLink));
        assertEquals('Back', normalizeText(module.$.sampleBackLink));
        assertFalse(isVisible(module.$.seeMoreLink));

        const items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item'));
        assertEquals(3, items.length);
        assertDeepEquals(
            ['RSVP to dinner', 'Pay electricity bill', 'Return your order'],
            items.map(item => normalizeText(item.$.title)));
        assertDeepEquals(
            ['Sat at 7pm', 'Due Friday', '5 days left'], items.map(item => {
              return normalizeText(
                  item.shadowRoot.querySelector('#deadlineChip')!);
            }));

        const firstItem = items[0]!;
        assertTrue(firstItem.controlsDisabled);
        const firstAutoBrowseButton =
            firstItem.shadowRoot.querySelector<CrButtonElement>(
                '#autoBrowseButton');
        assertTrue(isVisible(firstAutoBrowseButton));
        assertTrue(firstAutoBrowseButton!.disabled);
        assertEquals(
            null, items[1]!.shadowRoot.querySelector('#autoBrowseButton'));
        assertEquals(
            null, items[2]!.shadowRoot.querySelector('#autoBrowseButton'));
        assertTrue(firstItem.$.completeButton.disabled);
        assertTrue(firstItem.$.ctaButton.disabled);
        assertTrue(firstItem.$.moreActionsButton.disabled);

        // Clicking disabled controls does not trigger IPCs or open tabs.
        firstItem.$.completeButton.click();
        firstItem.$.ctaButton.click();
        firstItem.$.moreActionsButton.click();
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('updateTaskStatus'));
        assertEquals(0, windowProxy.getCallCount('open'));
        assertFalse(firstItem.$.menu.open);

        // Clicking Back exits sample mode back to the error state and restores
        // focus to the See sample to-dos link.
        module.$.sampleBackLink.focus();
        module.$.sampleBackLink.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.errorStateCard));
        assertFalse(isVisible(module.$.previewBadge));
        assertFalse(isVisible(module.$.taskList));
        assertFalse(isVisible(module.$.sampleBackLink));
        assertEquals(
            module.$.seeSampleTodosLink, module.shadowRoot.activeElement);

        // Re-enter sample mode with a populated lastGenerationTime: #updatedText
        // is hidden while #previewBadge is shown, then receiving real active
        // tasks exits sample mode and re-enables controls.
        await pushMetadata({
          hasError: true,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS - 2 * 60 * 1000),
        });
        module.$.seeSampleTodosLink.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.previewBadge));
        assertFalse(isVisible(module.$.updatedText));
        await pushTasks([createTask({id: 'real-1'})]);
        assertFalse(isVisible(module.$.previewBadge));
        assertTrue(isVisible(module.$.taskList));
        assertTrue(isVisible(module.$.seeMore));
        assertTrue(isVisible(module.$.seeMoreLink));
        assertFalse(isVisible(module.$.sampleBackLink));
        const realItems = module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item');
        assertEquals(1, realItems.length);
        assertFalse(realItems[0]!.controlsDisabled);
        assertFalse(realItems[0]!.$.completeButton.disabled);
        assertFalse(realItems[0]!.$.ctaButton.disabled);
        assertFalse(realItems[0]!.$.moreActionsButton.disabled);
      });

  test(
      'hides sample back link when remote initial generation starts with feedback',
      async () => {
        loadTimeData.overrideValues({
          launchpadFeedbackUrl: 'https://feedback.example.com/',
        });
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [],
          metadata: createMetadata({hasError: true}),
        }));
        const module = await createLaunchpadWidget();

        module.$.seeSampleTodosLink.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.sampleBackLink));
        assertTrue(isVisible(module.$.feedbackLink));

        await pushMetadata({isGenerating: true});
        assertTrue(isVisible(module.$.generatingCard));
        assertTrue(isVisible(module.$.seeMore));
        assertTrue(isVisible(module.$.feedbackLink));
        assertFalse(isVisible(module.$.sampleBackLink));
      });

  test(
      'task item controlsDisabled disables actuation and dismiss actions',
      async () => {
        loadTimeData.overrideValues({launchpadCanActOnWeb: true});
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [createTask({
            id: 'task-disabled',
            actions: [createBrowserTaskAction(
                'https://example.com', 'Do the thing')],
          })],
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();
        const item = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;

        // Open the menu before disabling controls to verify `willUpdate`
        // closes it.
        item.$.moreActionsButton.click();
        await microtasksFinished();
        assertTrue(item.$.menu.open);

        // Setting `controlsDisabled` guards handlers synchronously before Lit
        // flushes `disabled` onto the controls.
        item.controlsDisabled = true;
        const autoBrowseButton = item.shadowRoot.querySelector<CrButtonElement>(
            '#autoBrowseButton')!;
        autoBrowseButton.click();
        item.$.ctaButton.click();
        item.$.dismissButton.click();
        await microtasksFinished();
        assertFalse(item.$.menu.open);
        assertTrue(autoBrowseButton.disabled);
        assertTrue(item.$.ctaButton.disabled);
        assertTrue(item.$.dismissButton.disabled);
        assertEquals(0, handler.getCallCount('runTask'));
        assertEquals(0, handler.getCallCount('updateTaskStatus'));
        assertEquals(0, windowProxy.getCallCount('open'));

        // Toggling `controlsDisabled` on an existing item with a
        // `browserTaskAction` when `launchpadCanActOnWeb` is false shows a
        // disabled `#autoBrowseButton` and hides it again when re-enabled.
        loadTimeData.overrideValues({launchpadCanActOnWeb: false});
        handler.setResultFor('getTasks', Promise.resolve({
          tasks: [createTask({
            id: 'task-toggle-disabled',
            actions: [createBrowserTaskAction(
                'https://example.com', 'Do the thing')],
          })],
          metadata: createMetadata(),
        }));
        const nonActuationModule = await createLaunchpadWidget();
        const nonActuationItem =
            nonActuationModule.$.taskList.shadowRoot.querySelector(
                'ntp-launchpad-task-item')!;
        assertEquals(
            null,
            nonActuationItem.shadowRoot.querySelector('#autoBrowseButton'));

        nonActuationItem.controlsDisabled = true;
        await microtasksFinished();
        const disabledAutoBrowseButton =
            nonActuationItem.shadowRoot.querySelector<CrButtonElement>(
                '#autoBrowseButton');
        assertTrue(isVisible(disabledAutoBrowseButton));
        assertTrue(disabledAutoBrowseButton!.disabled);

        nonActuationItem.controlsDisabled = false;
        await microtasksFinished();
        assertEquals(
            null,
            nonActuationItem.shadowRoot.querySelector('#autoBrowseButton'));
      });

  test(
      'sample mode announces, moves focus, resets on disconnect, and clears ' +
          'after real tasks',
      async () => {
        const module = await createLaunchpadWidget();
        await pushMetadata({hasError: true});
        const announced =
            eventToPromise('cr-a11y-announcer-messages-sent', document.body);
        module.$.seeSampleTodosLink.focus();
        module.$.seeSampleTodosLink.click();
        const event: CrA11yAnnouncerMessagesSentEvent = await announced;
        assertTrue(event.detail.messages.includes('Showing sample to-dos'));
        await microtasksFinished();
        assertEquals(module.$.sampleBackLink, module.shadowRoot.activeElement);

        // Reconnecting resets sample mode and transient error state back to
        // the empty state.
        module.remove();
        document.body.append(module);
        await microtasksFinished();
        assertTrue(isVisible(module.$.emptyStateCard));
        assertFalse(isVisible(module.$.taskList));

        // Real tasks clear `showSampleTasks_`, so a subsequent empty update
        // returns to the empty state instead of showing sample tasks again.
        await pushMetadata({hasError: true});
        module.$.seeSampleTodosLink.click();
        await microtasksFinished();
        await pushTasks([createTask({id: 'real-1'})]);
        assertFalse(isVisible(module.$.previewBadge));
        assertTrue(isVisible(module.$.taskList));

        await pushMetadata({hasError: false});
        await pushTasks([]);
        assertTrue(isVisible(module.$.emptyStateCard));
        assertFalse(isVisible(module.$.taskList));

        // Clicking refresh while in sample mode clears sample mode so an empty
        // refresh result returns to the empty state.
        await pushMetadata({hasError: true});
        module.$.seeSampleTodosLink.click();
        await microtasksFinished();
        assertTrue(isVisible(module.$.taskList));
        handler.setResultFor('generateTasks', Promise.resolve({success: true}));
        module.$.refreshButton.click();
        await handler.whenCalled('generateTasks');
        await pushTasks([]);
        await pushMetadata({isGenerating: false, hasError: false});
        assertTrue(isVisible(module.$.emptyStateCard));
        assertFalse(isVisible(module.$.taskList));

        // Exiting sample mode before `updateComplete` settles does not focus
        // `#sampleBackLink`.
        await pushMetadata({hasError: true});
        module.$.seeSampleTodosLink.click();
        module.$.refreshButton.click();
        await handler.whenCalled('generateTasks');
        await pushMetadata({isGenerating: false, hasError: false});
        assertNotEquals(
            module.$.sampleBackLink, module.shadowRoot.activeElement);

        // Disconnecting before `updateComplete` settles does not focus
        // `#sampleBackLink`.
        await pushMetadata({hasError: true});
        module.$.seeSampleTodosLink.click();
        module.remove();
        await microtasksFinished();
        assertNotEquals(
            module.$.sampleBackLink, module.shadowRoot.activeElement);

        // Refreshing before `onSampleBackClick_()` `updateComplete` settles
        // does not steal focus onto `#seeSampleTodosLink`.
        const backModule = await createLaunchpadWidget();
        await pushMetadata({
          hasError: true,
          lastGenerationTime: createMojoTime(FIXED_NOW_MS),
        });
        backModule.$.seeSampleTodosLink.click();
        await microtasksFinished();
        const backRefreshGen = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('generateTasks', backRefreshGen.promise);
        backModule.$.sampleBackLink.click();
        backModule.$.refreshButton.focus();
        backModule.$.refreshButton.click();
        await handler.whenCalled('generateTasks');
        assertNotEquals(
            backModule.$.seeSampleTodosLink,
            backModule.shadowRoot.activeElement);
        backRefreshGen.resolve({success: true});
        await microtasksFinished();

        // Disconnecting before `onSampleBackClick_()` `updateComplete` settles
        // does not focus `#seeSampleTodosLink`.
        await pushMetadata({hasError: true});
        backModule.$.seeSampleTodosLink.click();
        await microtasksFinished();
        backModule.$.sampleBackLink.click();
        backModule.remove();
        await microtasksFinished();
        assertNotEquals(
            backModule.$.seeSampleTodosLink,
            backModule.shadowRoot.activeElement);
      });

  test(
      'completion waits for check-pop animation when animations enabled and ' +
          'flushes on disconnect or task reassignment',
      async () => {
        document.body.style.removeProperty('--cr-animations-disabled');
        windowProxy.setResultFor('matchMedia', {matches: false});

        const tasks: LaunchpadTask[] = [
          createTask({id: 'anim-1', title: 'Anim Task 1', score: 0.9}),
          createTask({id: 'anim-2', title: 'Anim Task 2', score: 0.8}),
          createTask({id: 'anim-3', title: 'Anim Task 3', score: 0.7}),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();
        const items = module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item');
        assertEquals(3, items.length);

        // 1. Completion waits for `animationend` on `#completeButton` and
        // clears the safety fallback timer when `animationend` arrives.
        const item1 = items[0]!;
        windowProxy.resetResolver('clearTimeout');
        item1.$.completeButton.click();
        await microtasksFinished();
        assertTrue(item1.$.taskCard.classList.contains('completing'));
        assertEquals('cr:check-circle', item1.$.completeButton.ironIcon);
        assertEquals(0, handler.getCallCount('updateTaskStatus'));

        item1.$.completeButton.dispatchEvent(new AnimationEvent(
            'animationend', {animationName: 'launchpad-check-pop'}));
        assertDeepEquals(
            ['anim-1', LaunchpadTaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));
        assertEquals(1, windowProxy.getCallCount('clearTimeout'));

        // 2. Disconnecting before `updateComplete` resolves still flushes the
        // pending completion immediately.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        const item2 = items[1]!;
        item2.$.completeButton.click();
        assertEquals(0, handler.getCallCount('updateTaskStatus'));
        item2.remove();
        assertDeepEquals(
            ['anim-2', LaunchpadTaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));

        // 3. Reassigning `task.id` before `updateComplete` resolves flushes the
        // old completion immediately.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        const item3 = items[2]!;
        item3.$.completeButton.click();
        assertEquals(0, handler.getCallCount('updateTaskStatus'));
        item3.task = createTask({id: 'anim-4', title: 'Anim Task 4'});
        assertDeepEquals(
            ['anim-3', LaunchpadTaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));
        await microtasksFinished();

        // 4. Fallback 300ms timeout fires `updateTaskStatus` if `animationend`
        // never arrives.
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        windowProxy.resetResolver('setTimeout');
        item3.$.completeButton.click();
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('updateTaskStatus'));
        const animTimeout = findTimeoutCall(300);
        assertTrue(!!animTimeout);
        animTimeout[0]();
        assertDeepEquals(
            ['anim-4', LaunchpadTaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));

        // 5. `prefers-reduced-motion: reduce` bypasses the animation delay
        // without `--cr-animations-disabled: 1`.
        windowProxy.setResultFor('matchMedia', {matches: true});
        handler.resetResolver('updateTaskStatus');
        handler.setResultFor(
            'updateTaskStatus', Promise.resolve({success: true}));
        item3.task = createTask({id: 'anim-5', title: 'Anim Task 5'});
        await microtasksFinished();
        windowProxy.resetResolver('setTimeout');
        item3.$.completeButton.click();
        assertDeepEquals(
            ['anim-5', LaunchpadTaskStatus.kCompleted],
            await handler.whenCalled('updateTaskStatus'));
        assertEquals(undefined, findTimeoutCall(300));
      });

  test('menu complete button marks task complete', async () => {
    const tasks: LaunchpadTask[] = [
      createTask({id: 'task-menu-complete', title: 'Menu Complete Task'}),
    ];
    handler.setResultFor('getTasks', Promise.resolve({
      tasks,
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();

    const item =
        module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;
    item.$.moreActionsButton.click();
    await microtasksFinished();
    assertTrue(item.$.menu.open);
    assertEquals('Mark complete', item.$.menuCompleteButton.textContent.trim());

    const resolver = new PromiseResolver<{success: boolean}>();
    handler.setResultFor('updateTaskStatus', resolver.promise);

    const usageFired = eventToPromise('usage', module);
    item.$.menuCompleteButton.click();
    await usageFired;
    await microtasksFinished();
    assertFalse(item.$.menu.open);
    assertTrue(item.$.menuCompleteButton.disabled);
    assertDeepEquals(
        ['task-menu-complete', LaunchpadTaskStatus.kCompleted],
        await handler.whenCalled('updateTaskStatus'));

    resolver.resolve({success: true});
    await microtasksFinished();
    assertTrue(item.$.taskCard.classList.contains('completing'));
    assertEquals('cr:check-circle', item.$.completeButton.ironIcon);
    assertTrue(item.$.menuCompleteButton.disabled);
    assertTrue(item.$.moreActionsButton.disabled);

    // Pushing a new task resets `isCompleting_`, and refreshing keeps
    // `#menuCompleteButton` and `#moreActionsButton` enabled.
    await pushTasks([createTask({id: 'task-after-complete', title: 'Next'})]);
    const nextItem =
        module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;
    assertFalse(nextItem.$.taskCard.classList.contains('completing'));
    assertFalse(nextItem.$.menuCompleteButton.disabled);

    handler.setResultFor('generateTasks', new Promise(() => {}));
    module.$.refreshButton.click();
    await microtasksFinished();
    assertFalse(nextItem.$.menuCompleteButton.disabled);
    assertFalse(nextItem.$.moreActionsButton.disabled);
  });

  test('menu view sources opens task source references in tabs', async () => {
    const tasks: LaunchpadTask[] = [
      createTask({
        id: 'task-no-sources',
        title: 'No Sources',
        score: 0.9,
        sourceReferences: [
          createGmailRef('javascript:alert(1)'),
          createHistoryRef('chrome://settings'),
        ],
      }),
      createTask({
        id: 'task-one-source',
        title: 'One Source',
        score: 0.8,
        sourceReferences: [
          createGmailRef('https://mail.google.com/mail/u/0/#inbox/1'),
        ],
      }),
      createTask({
        id: 'task-multi-sources',
        title: 'Multi Sources',
        score: 0.7,
        sourceReferences: [
          createGmailRef('https://mail.google.com/mail/u/0/#inbox/2'),
          createHistoryRef('https://docs.google.com/document/d/123'),
          createHistoryRef('https://docs.google.com/document/d/123'),
          createHistoryRef('chrome://history'),
        ],
      }),
    ];
    handler.setResultFor('getTasks', Promise.resolve({
      tasks,
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();

    const items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item'));
    assertEquals(3, items.length);

    // Task with no source references hides the view sources button.
    items[0]!.$.moreActionsButton.click();
    await microtasksFinished();
    assertEquals(
        null, items[0]!.shadowRoot.querySelector('#viewSourcesButton'));
    items[0]!.$.menu.close();
    await microtasksFinished();

    // Task with one source reference shows "View source" and opens a tab.
    items[1]!.$.moreActionsButton.click();
    await microtasksFinished();
    const oneSourceButton =
        items[1]!.shadowRoot.querySelector<HTMLButtonElement>(
            '#viewSourcesButton');
    assertTrue(!!oneSourceButton);
    assertEquals('View source', oneSourceButton.textContent.trim());
    const singleUsage = eventToPromise('usage', module);
    oneSourceButton.click();
    await singleUsage;
    assertEquals(
        'https://mail.google.com/mail/u/0/#inbox/1',
        await windowProxy.whenCalled('open'));
    assertEquals(0, handler.getCallCount('openUrlsInTabGroup'));
    await microtasksFinished();
    assertFalse(items[1]!.$.menu.open);

    // Task with multiple source references shows "View sources" and opens a
    // tab group with deduplicated HTTP(S) URLs, disabling while in flight.
    items[2]!.$.moreActionsButton.click();
    await microtasksFinished();
    const multiSourcesButton =
        items[2]!.shadowRoot.querySelector<HTMLButtonElement>(
            '#viewSourcesButton');
    assertTrue(!!multiSourcesButton);
    assertEquals('View sources', multiSourcesButton.textContent.trim());
    const tabGroupResolver = new PromiseResolver<{success: boolean}>();
    handler.setResultFor('openUrlsInTabGroup', tabGroupResolver.promise);
    const multiUsage = eventToPromise('usage', module);
    multiSourcesButton.click();
    // Rapid second click before Lit flushes `disabled` must not issue a
    // duplicate RPC.
    multiSourcesButton.click();
    await multiUsage;
    await microtasksFinished();
    assertFalse(items[2]!.$.menu.open);
    assertTrue(multiSourcesButton.disabled);
    assertEquals(1, handler.getCallCount('openUrlsInTabGroup'));
    assertDeepEquals(
        [
          'Multi Sources',
          [
            'https://mail.google.com/mail/u/0/#inbox/2',
            'https://docs.google.com/document/d/123',
          ],
        ],
        await handler.whenCalled('openUrlsInTabGroup'));

    tabGroupResolver.resolve({success: true});
    await microtasksFinished();
    assertFalse(multiSourcesButton.disabled);

    // Fallback to individual tabs when openUrlsInTabGroup returns false.
    windowProxy.resetResolver('open');
    handler.setResultFor(
        'openUrlsInTabGroup', Promise.resolve({success: false}));
    items[2]!.$.moreActionsButton.click();
    await microtasksFinished();
    items[2]!.shadowRoot.querySelector<HTMLButtonElement>(
                            '#viewSourcesButton')!.click();
    await microtasksFinished();
    assertEquals(2, windowProxy.getCallCount('open'));
  });

  test(
      'openTabsEpoch_ prevents stale fallback tabs on task reassignment',
      async () => {
        const tasks: LaunchpadTask[] = [
          createTask({
            id: 'task-1',
            title: 'Task 1',
            sourceReferences: [
              createGmailRef('https://mail.google.com/mail/u/0/#inbox/1'),
              createHistoryRef('https://docs.google.com/document/d/1'),
            ],
          }),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();
        const item = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;
        const resolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('openUrlsInTabGroup', resolver.promise);

        item.$.moreActionsButton.click();
        await microtasksFinished();
        item.shadowRoot.querySelector<HTMLButtonElement>(
                           '#viewSourcesButton')!.click();
        await microtasksFinished();

        // Reassigning a new task increments openTabsEpoch_ and resets lock.
        item.task = createTask({
          id: 'task-2',
          title: 'Task 2',
          sourceReferences: [
            createGmailRef('https://mail.google.com/mail/u/0/#inbox/2'),
            createHistoryRef('https://docs.google.com/document/d/2'),
          ],
        });
        await microtasksFinished();
        assertFalse(item.shadowRoot
                        .querySelector<HTMLButtonElement>(
                            '#viewSourcesButton')!.disabled);

        resolver.resolve({success: false});
        await microtasksFinished();
        assertEquals(0, windowProxy.getCallCount('open'));
      });

  test(
      'disconnectedCallback cancels stale openUrlsInTabGroup fallback',
      async () => {
        const tasks: LaunchpadTask[] = [
          createTask({
            id: 'task-disconnect',
            title: 'Disconnect Task',
            sourceReferences: [
              createGmailRef('https://mail.google.com/mail/u/0/#inbox/1'),
              createHistoryRef('https://docs.google.com/document/d/1'),
            ],
          }),
        ];
        handler.setResultFor('getTasks', Promise.resolve({
          tasks,
          metadata: createMetadata(),
        }));
        const module = await createLaunchpadWidget();
        const item = module.$.taskList.shadowRoot.querySelector(
            'ntp-launchpad-task-item')!;
        const resolver = new PromiseResolver<{success: boolean}>();
        handler.setResultFor('openUrlsInTabGroup', resolver.promise);

        item.$.moreActionsButton.click();
        await microtasksFinished();
        item.shadowRoot.querySelector<HTMLButtonElement>(
                           '#viewSourcesButton')!.click();
        await microtasksFinished();

        item.remove();
        resolver.resolve({success: false});
        await microtasksFinished();
        assertEquals(0, windowProxy.getCallCount('open'));
      });

  test('menu file a bug button respects launchpadBugReportUrl', async () => {
    const tasks: LaunchpadTask[] = [
      createTask({id: 'task-bug', title: 'Bug Task'}),
    ];
    handler.setResultFor('getTasks', Promise.resolve({
      tasks,
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();

    const item =
        module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;

    const closeMenu = async () => {
      const whenClosed = eventToPromise('close', item.$.menu);
      item.$.menu.close();
      await whenClosed;
      await microtasksFinished();
    };

    // Hidden by default when launchpadBugReportUrl is empty.
    item.$.moreActionsButton.click();
    await microtasksFinished();
    assertEquals(null, item.shadowRoot.querySelector('#fileBugButton'));
    await closeMenu();

    // Hidden when launchpadBugReportUrl is not a valid HTTPS URL.
    loadTimeData.overrideValues({launchpadBugReportUrl: 'javascript:alert(1)'});
    item.$.moreActionsButton.click();
    await microtasksFinished();
    assertEquals(null, item.shadowRoot.querySelector('#fileBugButton'));
    await closeMenu();

    loadTimeData.overrideValues({
      launchpadBugReportUrl: 'http://issues.chromium.org/issues/new',
    });
    item.$.moreActionsButton.click();
    await microtasksFinished();
    assertEquals(null, item.shadowRoot.querySelector('#fileBugButton'));
    await closeMenu();

    loadTimeData.overrideValues({launchpadBugReportUrl: '   '});
    item.$.moreActionsButton.click();
    await microtasksFinished();
    assertEquals(null, item.shadowRoot.querySelector('#fileBugButton'));
    await closeMenu();

    // Shown, trimmed, and opens the configured URL when valid HTTPS.
    loadTimeData.overrideValues({
      launchpadBugReportUrl: '  https://issues.chromium.org/issues/new  ',
    });
    item.$.moreActionsButton.click();
    await microtasksFinished();
    const fileBugButton =
        item.shadowRoot.querySelector<HTMLButtonElement>('#fileBugButton');
    assertTrue(!!fileBugButton);
    assertEquals('File a bug', fileBugButton.textContent.trim());
    const usageFired = eventToPromise('usage', module);
    fileBugButton.click();
    await usageFired;
    assertEquals(
        'https://issues.chromium.org/issues/new',
        await windowProxy.whenCalled('open'));
    await microtasksFinished();
    assertFalse(item.$.menu.open);
  });
  test('registers descriptor in module registry', async () => {
    const module =
        await ModuleRegistry.getInstance().initializeModuleById('launchpad', 0);
    assertTrue(!!module);
    assertEquals(launchpadDescriptor, module.descriptor);
    assertEquals(1, module.elements.length);
  });

  test('renders deadline chip when deadlineLabel is set', async () => {
    const module = await createLaunchpadWidget();
    const taskWithDeadline = createTask({
      id: 'with-deadline',
      title: 'With Deadline',
      deadlineLabel: 'Due today',
    });
    const taskWithoutDeadline = createTask({
      id: 'without-deadline',
      title: 'Without Deadline',
      deadlineLabel: '',
    });

    await pushTasks([taskWithDeadline, taskWithoutDeadline]);

    const todoCount =
        module.$.greeting.querySelector<HTMLElement>('#todoCount')!;
    assertEquals('2 to-dos', normalizeText(todoCount));
    assertEquals(
        getComputedStyle(module.$.greeting).color,
        getComputedStyle(todoCount).color);
    const items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(2, items.length);
    const chip = items[0]!.shadowRoot.querySelector('#deadlineChip');
    assertTrue(!!chip);
    assertEquals('Due today', chip.textContent.trim());
    assertEquals('Due today', chip.getAttribute('title'));
    assertEquals(null, items[1]!.shadowRoot.querySelector('#deadlineChip'));

    // Updating and clearing deadlineLabel via onTasksChanged updates the chip.
    await pushTasks([
      createTask({
        id: 'with-deadline',
        title: 'With Deadline',
        deadlineLabel: 'Due in 1 min',
      }),
    ]);
    const updatedItems = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(1, updatedItems.length);
    const updatedChip =
        updatedItems[0]!.shadowRoot.querySelector('#deadlineChip');
    assertTrue(!!updatedChip);
    assertEquals('Due in 1 min', updatedChip.textContent.trim());
    assertEquals('Due in 1 min', updatedChip.getAttribute('title'));

    await pushTasks([
      createTask({
        id: 'with-deadline',
        title: 'With Deadline',
        deadlineLabel: '',
      }),
    ]);
    const clearedItems = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(1, clearedItems.length);
    assertEquals(
        null, clearedItems[0]!.shadowRoot.querySelector('#deadlineChip'));

    // In a narrow 312px card, a long title truncates inline beside the chip
    // without overflowing the card.
    module.style.width = '312px';
    await pushTasks([
      createTask({
        id: 'long-deadline',
        title: 'Very long task title that truncates beside the deadline chip',
        deadlineLabel: 'Due in 23 hours 59 minutes',
      }),
    ]);
    const narrowItem =
        module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;
    const narrowChip =
        narrowItem.shadowRoot.querySelector<HTMLElement>('#deadlineChip')!;
    assertTrue(!!narrowChip);
    const cardRect = narrowItem.$.taskCard.getBoundingClientRect();
    const titleRect = narrowItem.$.title.getBoundingClientRect();
    const chipRect = narrowChip.getBoundingClientRect();
    assertTrue(chipRect.right <= cardRect.right + 1);
    assertTrue(titleRect.right <= chipRect.left + 1);
    assertTrue(narrowItem.$.title.scrollWidth > narrowItem.$.title.clientWidth);
  });

  suite('metrics', () => {
    let metrics: MetricsTracker;

    setup(() => {
      metrics = fakeMetricsPrivate();
    });

    test('records UserAction for task and widget controls', async () => {
      loadTimeData.overrideValues({launchpadCanActOnWeb: true});
      handler.setResultFor('getTasks', Promise.resolve({
        tasks: [
          createTask({
            id: '1',
            title: 'Task 1',
            actions: [
              createBrowserTaskAction(
                  'https://example.com/1', 'Do task 1', 'Open 1'),
            ],
          }),
          createTask({
            id: '2',
            title: 'Task 2',
            actions: [createHumanAction('https://example.com/2', 'Open 2')],
          }),
          createTask({
            id: '3',
            title: 'Task 3',
            actions: [createHumanAction('https://example.com/3', 'Open 3')],
          }),
        ],
        metadata: createMetadata(),
      }));

      const module = await createLaunchpadWidget();
      const items = module.$.taskList.shadowRoot.querySelectorAll(
          'ntp-launchpad-task-item');
      assertEquals(3, items.length);

      // TaskUrlClicked.
      items[0]!.$.ctaButton.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.Launchpad.UserAction',
              LaunchpadUserAction.TASK_URL_CLICKED));

      // AgentActuationTriggered.
      const autoBrowseButton =
          items[0]!.shadowRoot.querySelector<CrButtonElement>(
              '#autoBrowseButton');
      assertTrue(!!autoBrowseButton);
      autoBrowseButton.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.Launchpad.UserAction',
              LaunchpadUserAction.AGENT_ACTUATION_TRIGGERED));

      // TaskCompleted (inline complete button and menu complete button).
      items[0]!.$.completeButton.click();
      await microtasksFinished();
      items[2]!.$.moreActionsButton.click();
      await microtasksFinished();
      items[2]!.$.menuCompleteButton.click();
      await microtasksFinished();
      assertEquals(
          2,
          metrics.count(
              'NewTabPage.Launchpad.UserAction',
              LaunchpadUserAction.TASK_COMPLETED));

      // TaskDismissed.
      items[1]!.$.moreActionsButton.click();
      await microtasksFinished();
      items[1]!.$.dismissButton.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.Launchpad.UserAction',
              LaunchpadUserAction.TASK_DISMISSED));

      // RefreshClicked (and guarded while generating).
      const generateResolver = new PromiseResolver<{success: boolean}>();
      handler.setResultFor('generateTasks', generateResolver.promise);
      module.$.refreshButton.click();
      await microtasksFinished();
      module.$.refreshButton.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.Launchpad.UserAction',
              LaunchpadUserAction.REFRESH_CLICKED));
      generateResolver.resolve({success: true});
      await microtasksFinished();

      // ShowMoreClicked.
      module.$.seeMoreLink.addEventListener(
          'click', e => e.preventDefault(), {once : true});
      module.$.seeMoreLink.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.Launchpad.UserAction',
              LaunchpadUserAction.SHOW_MORE_CLICKED));

      assertEquals(7, metrics.count('NewTabPage.Launchpad.UserAction'));
    });

    test('records SHOW_MORE_CLICKED from empty state button', async () => {
      const module = await createLaunchpadWidget();
      module.$.emptyStateSeeMoreButton.click();
      await microtasksFinished();
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.Launchpad.UserAction',
              LaunchpadUserAction.SHOW_MORE_CLICKED));
      assertEquals(1, metrics.count('NewTabPage.Launchpad.UserAction'));
    });

    test('does not record UserAction when task controls are disabled', async () => {
      loadTimeData.overrideValues({launchpadCanActOnWeb: true});
      handler.setResultFor('getTasks', Promise.resolve({
        tasks: [createTask({
          id: '1',
          actions:
              [createBrowserTaskAction('https://example.com/1', 'Do task 1')],
        })],
        metadata: createMetadata(),
      }));

      const module = await createLaunchpadWidget();
      const item =
          module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;
      const autoBrowseButton =
          item.shadowRoot.querySelector<CrButtonElement>('#autoBrowseButton')!;

      item.controlsDisabled = true;
      await microtasksFinished();
      item.$.completeButton.click();
      item.$.menuCompleteButton.click();
      item.$.ctaButton.click();
      autoBrowseButton.click();
      item.$.dismissButton.click();
      await microtasksFinished();
      assertEquals(0, metrics.count('NewTabPage.Launchpad.UserAction'));

      item.controlsDisabled = false;
      item.isRefreshing = true;
      await microtasksFinished();
      autoBrowseButton.click();
      await microtasksFinished();
      assertEquals(0, metrics.count('NewTabPage.Launchpad.UserAction'));
    });

    test(
        'records view-references CTA and ignores clicks while IPCs are in flight',
        async () => {
          loadTimeData.overrideValues({launchpadCanActOnWeb: true});
          handler.setResultFor('getTasks', Promise.resolve({
            tasks: [
              createTask({
                id: '1',
                title: 'Task 1',
                actions: [
                  createBrowserTaskAction(
                      'https://example.com/1', 'Do task 1', 'Open 1'),
                ],
              }),
              createTask({
                id: '2',
                title: 'Task 2',
                actions: [createViewReferencesAction([
                  createHistoryRef('https://example.com/a'),
                  createHistoryRef('https://example.com/b'),
                ])],
              }),
            ],
            metadata: createMetadata(),
          }));

          const module = await createLaunchpadWidget();
          const items = module.$.taskList.shadowRoot.querySelectorAll(
              'ntp-launchpad-task-item');
          assertEquals(2, items.length);

          // View-references CTA records TASK_URL_CLICKED once while
          // openUrlsInTabGroup is in flight.
          const openTabsResolver = new PromiseResolver<{success: boolean}>();
          handler.setResultFor('openUrlsInTabGroup', openTabsResolver.promise);
          items[1]!.$.ctaButton.click();
          await microtasksFinished();
          items[1]!.$.ctaButton.click();
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.Launchpad.UserAction',
                  LaunchpadUserAction.TASK_URL_CLICKED));
          openTabsResolver.resolve({success: true});
          await microtasksFinished();

          // AgentActuationTriggered is guarded while runTask is in flight.
          const runTaskResolver = new PromiseResolver<{success: boolean}>();
          handler.setResultFor('runTask', runTaskResolver.promise);
          const autoBrowseButton =
              items[0]!.shadowRoot.querySelector<CrButtonElement>(
                  '#autoBrowseButton');
          assertTrue(!!autoBrowseButton);
          autoBrowseButton.click();
          await microtasksFinished();
          autoBrowseButton.click();
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.Launchpad.UserAction',
                  LaunchpadUserAction.AGENT_ACTUATION_TRIGGERED));
          runTaskResolver.resolve({success: true});
          await microtasksFinished();

          // TaskCompleted is guarded while updateTaskStatus is in flight.
          const completeResolver = new PromiseResolver<{success: boolean}>();
          handler.setResultFor('updateTaskStatus', completeResolver.promise);
          items[0]!.$.completeButton.click();
          await microtasksFinished();
          items[0]!.$.completeButton.click();
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.Launchpad.UserAction',
                  LaunchpadUserAction.TASK_COMPLETED));
          completeResolver.resolve({success: true});
          await microtasksFinished();

          // TaskDismissed is guarded while updateTaskStatus is in flight.
          const dismissResolver = new PromiseResolver<{success: boolean}>();
          handler.setResultFor('updateTaskStatus', dismissResolver.promise);
          items[1]!.$.moreActionsButton.click();
          await microtasksFinished();
          items[1]!.$.dismissButton.click();
          await microtasksFinished();
          items[1]!.$.dismissButton.click();
          await microtasksFinished();
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.Launchpad.UserAction',
                  LaunchpadUserAction.TASK_DISMISSED));
          dismissResolver.resolve({success: true});
          await microtasksFinished();

          assertEquals(4, metrics.count('NewTabPage.Launchpad.UserAction'));
        });
  });

  test('suppresses entry animation when reconnected after loading', async () => {
    document.body.style.removeProperty('--cr-animations-disabled');
    handler.setResultFor('getTasks', Promise.resolve({
      tasks: [createTask({id: 'task-1', title: 'Task 1'})],
      metadata: createMetadata(),
    }));
    const module = await createLaunchpadWidget();
    assertFalse(module.hasAttribute('suppress-entry-animation'));
    assertEquals(
        'launchpad-card-in',
        getComputedStyle(module.$.greetingRow).animationName);
    assertEquals(
        'launchpad-card-in',
        getComputedStyle(module.$.taskList).animationName);

    // Moving the widget in the DOM disconnects and reconnects it; entry
    // animations must be suppressed so the card does not flash.
    module.remove();
    document.body.append(module);
    await microtasksFinished();

    assertTrue(module.hasAttribute('suppress-entry-animation'));
    assertEquals('none', getComputedStyle(module.$.greetingRow).animationName);
    assertEquals('none', getComputedStyle(module.$.taskList).animationName);
  });
});
