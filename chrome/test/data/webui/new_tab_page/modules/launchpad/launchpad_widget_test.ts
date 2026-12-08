// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {CrButtonElement, DisableModuleEvent, LaunchpadAction, LaunchpadSourceReference, LaunchpadTask, LaunchpadWidgetElement} from 'chrome://new-tab-page/lazy_load.js';
import {launchpadDescriptor, LaunchpadPageHandlerRemote, launchpadProxyFactory, LaunchpadTaskStatus, MAX_URLS_TO_OPEN_IN_TAB_GROUP, ModuleRegistry} from 'chrome://new-tab-page/lazy_load.js';
import type {CrA11yAnnouncerMessagesSentEvent} from 'chrome://new-tab-page/new_tab_page.js';
import {getAnnouncerInstance, WindowProxy} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertDeepEquals, assertEquals, assertFalse, assertLT, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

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
    deadline: null,
    ...overrides,
  };
}

suite('NewTabPageModulesLaunchpadWidgetTest', () => {
  let handler: TestMock<LaunchpadPageHandlerRemote>&LaunchpadPageHandlerRemote;
  let windowProxy: TestMock<WindowProxy>;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({launchpadCanActOnWeb: false});
    windowProxy = installMock(WindowProxy);
    windowProxy.setResultFor('now', 0);
    handler = TestMock.fromClass(LaunchpadPageHandlerRemote);
    handler.setResultFor(
        'openUrlsInTabGroup', Promise.resolve({success: true}));
    handler.setResultFor('runTask', Promise.resolve({success: true}));
    const {instance} = launchpadProxyFactory.createForTest(handler);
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
    document.body.append(module);
    await microtasksFinished();
    return module;
  }

  function normalizeText(element: HTMLElement): string {
    return element.textContent.replace(/\s+/g, ' ').trim();
  }

  test('shows zero state greeting and empty card by default', async () => {
    const module = await createLaunchpadWidget();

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

    assertTrue(isVisible(module.$.greeting));
    assertEquals('You’re all caught up', normalizeText(module.$.greeting));
    assertTrue(isVisible(module.$.emptyStateCard));
    assertEquals(
        'No pending to-dos right now', normalizeText(module.$.emptyStateTitle));
    assertEquals(
        'Chrome Launchpad will surface new tasks from your connected apps ' +
            'as they come up.',
        normalizeText(module.$.emptyStateDescription));
    assertFalse(isVisible(module.$.generatingCard));
    assertFalse(isVisible(module.$.taskList));

    module.userName = 'Camille';
    await microtasksFinished();
    assertEquals(
        'Hi Camille 👋 You’re all caught up', normalizeText(module.$.greeting));

    module.userName = '   ';
    await microtasksFinished();
    assertEquals('You’re all caught up', normalizeText(module.$.greeting));
  });

  test(
      'renders task cards, populated greeting, and see more link', async () => {
        loadTimeData.overrideValues({launchpadCanActOnWeb: true});
        const module = await createLaunchpadWidget();
        const singleTask: LaunchpadTask[] = [
          createTask({
            id: '1',
            title: 'Check in for your flight from LAX-OGG',
            description:
                'Qatar Airways QR 572, confirmation ABJE48, passport required',
            actions: [createBrowserTaskAction(
                'https://example.com/checkin', 'Check in for flight QR 572',
                'Check-in')],
          }),
        ];
        module.tasks = singleTask;
        await microtasksFinished();

        assertTrue(isVisible(module.$.greeting));
        assertEquals(
            'You have 1 to-do to catch up on',
            normalizeText(module.$.greeting));
        assertFalse(isVisible(module.$.emptyStateCard));
        assertTrue(isVisible(module.$.taskList));
        assertTrue(isVisible(module.$.taskList.$.seeMore));
        assertEquals(
            'chrome://context-hub/#launchpad',
            module.$.taskList.$.seeMoreLink.href);
        assertEquals('_blank', module.$.taskList.$.seeMoreLink.target);
        assertEquals('noopener', module.$.taskList.$.seeMoreLink.rel);
        assertEquals(
            'See more', normalizeText(module.$.taskList.$.seeMoreLink));
        assertEquals(
            'See more Chrome Launchpad to-dos',
            module.$.taskList.$.seeMoreLink.getAttribute('aria-label'));

        const tasks: LaunchpadTask[] = [
          ...singleTask,
          createTask({
            id: '2',
            title: 'RSVP to Maya\'s birthday party',
            description: 'Saturday, June 7 at 6 PM',
            actions: [createBrowserTaskAction(
                'https://example.com/rsvp', 'RSVP to Maya birthday party',
                'RSVP')],
          }),
        ];
        module.userName = 'Camille';
        module.tasks = tasks;
        await microtasksFinished();

        assertTrue(isVisible(module.$.greeting));
        assertEquals(
            'Hi Camille 👋 You have 2 to-dos to catch up on',
            normalizeText(module.$.greeting));
        assertFalse(isVisible(module.$.emptyStateCard));
        assertTrue(isVisible(module.$.taskList));

        const items = module.$.taskList.shadowRoot.querySelectorAll(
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

        const usageFired = eventToPromise('usage', module);
        const listenerOptions: AddEventListenerOptions = {once: true};
        module.$.taskList.$.seeMoreLink.addEventListener(
            'click', e => e.preventDefault(), listenerOptions);
        module.$.taskList.$.seeMoreLink.click();
        await usageFired;

        module.tasks = [];
        await microtasksFinished();
        assertTrue(isVisible(module.$.greeting));
        assertEquals(
            'Hi Camille 👋 You’re all caught up',
            normalizeText(module.$.greeting));
        assertTrue(isVisible(module.$.emptyStateCard));
        assertFalse(isVisible(module.$.taskList));
      });

  test('shows generating loading card while generating', async () => {
    loadTimeData.overrideValues({launchpadCanActOnWeb: true});
    const module = await createLaunchpadWidget();
    const tasks: LaunchpadTask[] = [
      createTask({
        id: '1',
        title: 'Check in for your flight from LAX-OGG',
        description: 'Qatar Airways QR 572',
        actions: [createBrowserTaskAction(
            'https://example.com/checkin', 'Check in for flight', 'Check-in')],
      }),
    ];
    const announced =
        eventToPromise('cr-a11y-announcer-messages-sent', document.body);
    module.tasks = tasks;
    module.isRunningInitialGeneration = true;
    module.isRefreshing = true;
    await microtasksFinished();

    assertTrue(isVisible(module.$.moduleHeader));
    assertFalse(isVisible(module.$.headerActions));
    assertFalse(isVisible(module.$.greeting));
    assertFalse(isVisible(module.$.emptyStateCard));
    assertFalse(isVisible(module.$.taskList));
    assertTrue(isVisible(module.$.generatingCard));
    assertEquals(
        'Generating your to-dos…', normalizeText(module.$.generatingTitle));
    assertEquals(
        'Finding pending tasks in your connected sources.',
        normalizeText(module.$.generatingDescription));
    assertEquals(3, module.shadowRoot.querySelectorAll('.shimmer-bar').length);
    const announcementEvent: CrA11yAnnouncerMessagesSentEvent = await announced;
    assertDeepEquals(
        ['Generating your to-dos…'], announcementEvent.detail.messages);

    module.isRefreshing = false;
    module.isRunningInitialGeneration = false;
    await microtasksFinished();
    assertTrue(isVisible(module.$.headerActions));
    assertTrue(isVisible(module.$.greeting));
    assertFalse(isVisible(module.$.generatingCard));
    assertTrue(isVisible(module.$.taskList));
  });

  test(
      'shows header refresh status and adapts layout across widths',
      async () => {
        const module = await createLaunchpadWidget();
        module.lastUpdatedText = 'Updated 5m ago';
        await microtasksFinished();

        for (const width of ['728px', '460px']) {
          module.style.width = width;
          module.isRefreshing = false;
          await microtasksFinished();

          assertEquals('18px', getComputedStyle(module.$.greeting).fontSize);
          assertTrue(isVisible(module.$.updatedText));
          assertEquals('Updated 5m ago', normalizeText(module.$.updatedText));
          assertTrue(isVisible(module.$.refreshButton));
          assertFalse(isVisible(module.$.refreshingStatus));

          const refreshAnnounced =
              eventToPromise('cr-a11y-announcer-messages-sent', document.body);
          module.isRefreshing = true;
          await microtasksFinished();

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
          module.isRefreshing = false;
          await microtasksFinished();

          assertEquals('15px', getComputedStyle(module.$.greeting).fontSize);
          assertFalse(isVisible(module.$.updatedText));
          assertTrue(isVisible(module.$.refreshButton));

          const refreshAnnounced =
              eventToPromise('cr-a11y-announcer-messages-sent', document.body);
          module.isRefreshing = true;
          await microtasksFinished();

          assertTrue(isVisible(module.$.refreshingStatus));
          assertTrue(isVisible(module.$.refreshSpinner));
          assertFalse(isVisible(module.$.refreshingText));
          const refreshEvent: CrA11yAnnouncerMessagesSentEvent =
              await refreshAnnounced;
          assertDeepEquals(['Refreshing to-dos'], refreshEvent.detail.messages);
        }
      });

  test('renders structured action labels and autobrowse gating', async () => {
    const module = await createLaunchpadWidget();
    const tasks: LaunchpadTask[] = [
      createTask({
        id: 'human-custom',
        title: 'Register Breville espresso machine recall',
        description:
            'Model 1G2G heating element recall, qualifies for free replacement',
        actions: [createHumanAction(
            'https://example.com/recall', '  Register now  ')],
      }),
      createTask({
        id: 'human-default',
        title: 'Pay electricity bill',
        description: 'Due Friday',
        actions: [createHumanAction('https://example.com/bill', '   ')],
      }),
      createTask({
        id: 'refs-single',
        title: 'Review single email',
        actions: [createViewReferencesAction([
          createGmailRef('https://mail.google.com/mail/u/0/#inbox/1'),
          createHistoryRef('chrome://settings'),
        ])],
      }),
      createTask({
        id: 'refs-multi',
        title: 'Plan trip',
        actions: [createViewReferencesAction([
          createGmailRef('https://mail.google.com/mail/u/0/#inbox/2'),
          createHistoryRef('https://example.com/hotels'),
          createHistoryRef('javascript:alert(1)'),
        ])],
      }),
      createTask({
        id: 'refs-custom',
        title: 'Review sources',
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
        actions: [createBrowserTaskAction(
            'https://example.com/tour', 'Book an apartment tour', '')],
      }),
    ];
    module.tasks = tasks;
    await microtasksFinished();

    const items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(6, items.length);

    const expectedLabels = [
      'Register now',
      'Open tab',
      'Open tab',
      'Open tabs',
      'Open sources',
      'Open tab',
    ];
    for (let i = 0; i < items.length; i++) {
      const item = items[i]!;
      assertTrue(isVisible(item.$.taskActions));
      assertTrue(isVisible(item.$.ctaButton));
      assertEquals(expectedLabels[i], item.$.ctaButton.textContent.trim());
      assertEquals(expectedLabels[i], item.$.ctaButton.title);
      // With launchpadCanActOnWeb=false, autobrowse is hidden for all actions.
      assertEquals(null, item.shadowRoot.querySelector('#autoBrowseButton'));
    }

    // With launchpadCanActOnWeb=true, only BrowserTaskAction shows autobrowse.
    loadTimeData.overrideValues({launchpadCanActOnWeb: true});
    const updatedTasks: LaunchpadTask[] = [
      createTask({
        id: 'human-with-ab-enabled',
        title: 'Pay bill',
        actions: [createHumanAction('https://example.com/bill', 'Pay')],
      }),
      createTask({
        id: 'browser-with-ab-enabled',
        title: 'Book apartment tour',
        actions: [createBrowserTaskAction(
            'https://example.com/tour', 'Book an apartment tour', 'Book')],
      }),
    ];
    module.tasks = updatedTasks;
    await microtasksFinished();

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
    const module = await createLaunchpadWidget();
    const tasks: LaunchpadTask[] = [
      createTask({
        id: 'human-click',
        title: 'Register espresso machine recall',
        actions:
            [createHumanAction('https://example.com/recall', 'Register now')],
      }),
    ];
    module.tasks = tasks;
    await microtasksFinished();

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
        const module = await createLaunchpadWidget();
        const tasks: LaunchpadTask[] = [
          createTask({
            id: 'refs-single',
            title: 'Review single email',
            actions: [createViewReferencesAction([
              createGmailRef('https://mail.google.com/mail/u/0/#inbox/1'),
              createHistoryRef('https://mail.google.com/mail/u/0/#inbox/1'),
              createHistoryRef('chrome://settings'),
            ])],
          }),
          createTask({
            id: 'refs-multi',
            title: 'Plan trip',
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
            actions: [createViewReferencesAction([
              createHistoryRef('https://example.com/a'),
              createHistoryRef('https://example.com/b'),
            ])],
          }),
        ];
        module.tasks = tasks;
        await microtasksFinished();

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
        module.tasks = manyTasks;
        await microtasksFinished();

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
    const module = await createLaunchpadWidget();
    const tasks: LaunchpadTask[] = [
      createTask({
        id: 'ab-1',
        title: 'Book apartment tour',
        actions: [createBrowserTaskAction(
            'https://example.com/tour',
            'Book an apartment tour at https://example.com/tour', 'Book')],
      }),
    ];
    module.tasks = tasks;
    await microtasksFinished();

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

    // Disabled while parent widget is refreshing (disableRunTask=true).
    module.isRefreshing = true;
    await microtasksFinished();
    assertTrue(autoBrowseButton.disabled);
    autoBrowseButton.click();
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('runTask'));

    module.isRefreshing = false;
    await microtasksFinished();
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
    const module = await createLaunchpadWidget();
    const tasks: LaunchpadTask[] = [
      createTask({id: 'empty', title: 'No actions', actions: []}),
      createTask({
        id: 'bad-human',
        title: 'Bad human URL',
        actions: [createHumanAction('javascript:alert(1)', 'Click')],
      }),
      createTask({
        id: 'bad-refs',
        title: 'Bad refs',
        actions: [createViewReferencesAction([
          createHistoryRef('chrome://settings'),
        ])],
      }),
      createTask({
        id: 'empty-prompt',
        title: 'Empty browser task prompt',
        actions:
            [createBrowserTaskAction('https://example.com/ok', '   ', 'Run')],
      }),
      createTask({
        id: 'bad-ab-url',
        title: 'Bad browser task URL',
        actions:
            [createBrowserTaskAction('file:///etc/passwd', 'Run task', 'Run')],
      }),
    ];
    module.tasks = tasks;
    await microtasksFinished();

    const items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(5, items.length);
    for (const item of items) {
      assertFalse(isVisible(item.$.taskActions));
      assertEquals(null, item.shadowRoot.querySelector('#autoBrowseButton'));
      assertFalse(isVisible(item.$.ctaButton));
    }
  });

  test('preserves special characters in task title aria-labels', async () => {
    loadTimeData.overrideValues({launchpadCanActOnWeb: true});
    const module = await createLaunchpadWidget();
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
    module.tasks = tasks;
    await microtasksFinished();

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
      'adapts task card layout and reading flow across responsive widths',
      async () => {
        loadTimeData.overrideValues({launchpadCanActOnWeb: true});
        const module = await createLaunchpadWidget();
        const tasks: LaunchpadTask[] = [
          createTask({
            id: '7',
            title: 'Book Grandview Complex apartment tour on Zillow',
            description: '2BR/2BA matches your saved filters, Fri 2:00 PM open',
            actions: [createBrowserTaskAction(
                'https://example.com/zillow', 'Book apartment tour',
                'A very long localized call to action label that must ' +
                    'truncate')],
          }),
          createTask({
            id: '8',
            title: 'Check in for your flight from LAX-OGG',
            description: 'Qatar Airways QR 572, confirmation ABJE48',
            actions: [createBrowserTaskAction(
                'https://example.com/flight', 'Check in for flight',
                'Another long localized call to action label that truncates')],
          }),
        ];
        module.tasks = tasks;
        await microtasksFinished();

        const items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item'));
        assertEquals(tasks.length, items.length);

        const initialAutoBrowseButtons = items.map(
            item => item.shadowRoot.querySelector<HTMLElement>(
                '#autoBrowseButton')!);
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

  test('registers descriptor in module registry', async () => {
    const module =
        await ModuleRegistry.getInstance().initializeModuleById('launchpad', 0);
    assertTrue(!!module);
    assertEquals(launchpadDescriptor, module.descriptor);
    assertEquals(1, module.elements.length);
  });
});
