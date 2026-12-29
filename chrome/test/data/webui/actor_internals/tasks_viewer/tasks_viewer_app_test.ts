// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://actor-internals/tasks_viewer/app.js';

import {browserProxyFactory, Lifecycle, SurfaceType, TaskListHandlerRemote, UserRequestKind} from 'chrome://actor-internals/tasks_viewer/actor_task.mojom-webui.js';
import type {Task, TaskListClientRemote} from 'chrome://actor-internals/tasks_viewer/actor_task.mojom-webui.js';
import type {ActorTaskViewerAppElement} from 'chrome://actor-internals/tasks_viewer/app.js';
import type {ActorTaskCardElement} from 'chrome://actor-internals/tasks_viewer/task_card.js';
import type {ActorTaskDetailElement} from 'chrome://actor-internals/tasks_viewer/task_detail.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

function makeTask(overrides: Partial<Task> = {}): Task {
  return {
    id: 1,
    callerId: 'caller-default',
    title: 'Book a flight',
    lifecycle: Lifecycle.kRunning,
    phase: null,
    userRequest: null,
    outcomeCode: null,
    worklog: [],
    startTime: new Date('2026-12-10T01:00:00.000Z'),
    allowedControls: {
      stop: false,
      pause: false,
      takeOver: false,
      resume: false,
    },
    surfaceType: SurfaceType.kNone,
    ...overrides,
  };
}

function registerViewerHarness() {
  let app: ActorTaskViewerAppElement|null = null;
  let handler: TestMock<TaskListHandlerRemote>&TaskListHandlerRemote;
  let remote: TaskListClientRemote;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = TestMock.fromClass(TaskListHandlerRemote);
    const proxy = browserProxyFactory.createForTest(handler);
    remote = proxy.remote;
    browserProxyFactory.setInstance(proxy.instance);
  });

  teardown(() => {
    app?.remove();
    app = null;
    browserProxyFactory.getInstance().callbackRouter.$.close();
  });

  async function mountApp(): Promise<ActorTaskViewerAppElement> {
    const element = document.createElement('actor-task-viewer-app');
    app = element;
    document.body.appendChild(element);
    await microtasksFinished();
    return element;
  }

  function getNavCount(
      el: ActorTaskViewerAppElement, id: 'navNow'|'navHistory'): string {
    return el.shadowRoot.querySelector(`#${id} .nav-count`)!.textContent.trim();
  }

  async function flushLiveEvents(): Promise<void> {
    await remote.$.flushForTesting();
    await microtasksFinished();
  }

  function getCards(el: ActorTaskViewerAppElement): ActorTaskCardElement[] {
    return Array.from(el.shadowRoot.querySelectorAll<ActorTaskCardElement>(
        'actor-task-card'));
  }

  function getCard(
      el: ActorTaskViewerAppElement, taskId: number): ActorTaskCardElement {
    const card = el.shadowRoot.querySelector<ActorTaskCardElement>(
        `actor-task-card[data-task-id="${taskId}"]`);
    assertTrue(!!card);
    return card;
  }

  function getDetail(el: ActorTaskViewerAppElement): ActorTaskDetailElement|
      null {
    return el.shadowRoot.querySelector<ActorTaskDetailElement>(
        'actor-task-detail');
  }

  async function openTask(card: ActorTaskCardElement): Promise<void> {
    card.$.openButton.click();
    await microtasksFinished();
  }

  return {
    getHandler: () => handler,
    getRemote: () => remote,
    mountApp,
    getNavCount,
    flushLiveEvents,
    getCards,
    getCard,
    getDetail,
    openTask,
  };
}

suite('ActorTaskViewerAppTest', () => {
  const harness = registerViewerHarness();
  let handler: TestMock<TaskListHandlerRemote>&TaskListHandlerRemote;
  let remote: TaskListClientRemote;

  setup(() => {
    handler = harness.getHandler();
    remote = harness.getRemote();
  });

  const {
    mountApp,
    getNavCount,
    flushLiveEvents,
    getCards,
    getCard,
    getDetail,
    openTask,
  } = harness;

  test('ShowsLoadingThenEmptyStateWhenNoTasks', async () => {
    const el = await mountApp();

    const loadingEl = el.shadowRoot.querySelector('#loadingState');
    assertTrue(!!loadingEl);
    assertEquals('status', loadingEl.getAttribute('role'));
    assertFalse(!!el.shadowRoot.querySelector('#emptyState'));
    assertFalse(!!el.shadowRoot.querySelector('#taskList'));

    remote.onTasksSnapshot([]);
    await flushLiveEvents();

    assertFalse(!!el.shadowRoot.querySelector('#loadingState'));
    const emptyEl = el.shadowRoot.querySelector('#emptyState');
    assertTrue(!!emptyEl);
    assertEquals('status', emptyEl.getAttribute('role'));
    assertEquals('No actor tasks.', emptyEl.textContent.trim());
    assertFalse(!!el.shadowRoot.querySelector('#taskList'));
    assertEquals('0', getNavCount(el, 'navNow'));
    assertEquals('0', getNavCount(el, 'navHistory'));
  });

  test('RendersInitialTasksAcrossNowAndHistoryAndDetailFields', async () => {
    const el = await mountApp();
    const start1 = new Date('2026-12-10T01:00:00.000Z');
    const worklogTime1 = new Date('2026-12-10T01:01:00.000Z');
    const worklogTime2 = new Date('2026-12-10T01:02:00.000Z');

    remote.onTasksSnapshot([
      makeTask({
        id: 11,
        callerId: 'caller-a',
        title: 'Check flights',
        lifecycle: Lifecycle.kNeedsUser,
        phase: 'awaiting_sign_in',
        userRequest: {
          id: 1,
          kind: UserRequestKind.kSignIn,
          title: '',
          message: 'Please sign in to continue.',
          options: [],
          allowsFreeText: false,
        },
        outcomeCode: 'partial',
        worklog: [
          {time: worklogTime1, text: 'Opened airline site'},
          {time: worklogTime2, text: 'Entered dates'},
        ],
        startTime: start1,
        surfaceType: SurfaceType.kTab,
      }),
      makeTask({
        id: 12,
        callerId: '',
        title: '',
        lifecycle: Lifecycle.kRunning,
        surfaceType: SurfaceType.kHeadless,
      }),
      makeTask({
        id: 13,
        callerId: 'caller-c',
        title: 'Finished task',
        lifecycle: Lifecycle.kSucceeded,
        userRequest: {
          id: 2,
          kind: UserRequestKind.kConfirmation,
          title: '',
          message: '',
          options: [],
          allowsFreeText: false,
        },
        startTime: new Date(NaN),
        surfaceType: SurfaceType.kNone,
      }),
    ]);
    await flushLiveEvents();

    assertEquals('2', getNavCount(el, 'navNow'));
    assertEquals('1', getNavCount(el, 'navHistory'));
    assertEquals(
        'Running now',
        el.shadowRoot.querySelector('#sectionHeading')!.textContent.trim());

    let cards = getCards(el);
    assertEquals(2, cards.length);

    const card1 = cards[0]!;
    assertEquals(
        '#11', card1.shadowRoot.querySelector('.ui-id')!.textContent.trim());
    assertEquals(
        'Check flights',
        card1.shadowRoot.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Needs you',
        card1.shadowRoot.querySelector('.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: Tab',
        card1.shadowRoot.querySelector('.surface-badge')!.textContent.trim());
    assertEquals(
        'caller-a',
        card1.shadowRoot.querySelector('.caller-id')!.textContent.trim());
    assertEquals(
        'Please sign in to continue.',
        card1.shadowRoot.querySelector('.card-summary')!.textContent.trim());

    // Open detail view for task 11 and verify overview + chronological worklog.
    await openTask(card1);

    assertFalse(
        el.shadowRoot.querySelector('#navNow')!.hasAttribute('aria-current'));
    assertFalse(el.shadowRoot.querySelector('#navHistory')!.hasAttribute(
        'aria-current'));
    let detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals(
        'Check flights',
        detail.shadowRoot.querySelector('#detailTitle')!.textContent.trim());
    assertEquals(
        'Tab',
        detail.shadowRoot.querySelector('.surface-badge')!.textContent.trim());
    assertEquals(
        '11', detail.shadowRoot.querySelector('.ui-id')!.textContent.trim());
    assertEquals(
        'caller-a',
        detail.shadowRoot.querySelector('.caller-id')!.textContent.trim());
    const detailStartTime = detail.shadowRoot.querySelector('.start-time')!;
    assertEquals(
        start1.toISOString(), detailStartTime.getAttribute('datetime'));
    assertEquals(start1.toISOString(), detailStartTime.getAttribute('title'));
    assertTrue(
        detailStartTime.textContent.trim().length > 0 &&
        detailStartTime.textContent.trim() !== 'N/A');
    assertEquals(
        'awaiting_sign_in',
        detail.shadowRoot.querySelector('.phase')!.textContent.trim());
    assertEquals(
        'partial',
        detail.shadowRoot.querySelector('.outcome-code')!.textContent.trim());
    const detail1UserReq = detail.shadowRoot.querySelector('.user-request');
    assertTrue(!!detail1UserReq);
    assertTrue(detail1UserReq.textContent.includes('User request (Sign in):'));
    assertTrue(
        detail1UserReq.textContent.includes('Please sign in to continue.'));
    assertEquals(
        'Waiting for you',
        detail.shadowRoot.querySelector(
                             '#activityStatusLabel')!.textContent.trim());
    const worklogList = detail.shadowRoot.querySelector('#worklogList');
    assertTrue(!!worklogList);
    assertEquals('OL', worklogList.tagName);
    const detailWorklog = worklogList.querySelectorAll('.worklog-entry');
    assertEquals(2, detailWorklog.length);
    assertEquals(
        worklogTime1.toISOString(),
        detailWorklog[0]!.querySelector('.worklog-time')!.getAttribute(
            'datetime'));
    assertTrue(detailWorklog[0]!.textContent.includes('Opened airline site'));
    assertEquals(
        worklogTime2.toISOString(),
        detailWorklog[1]!.querySelector('.worklog-time')!.getAttribute(
            'datetime'));
    assertTrue(detailWorklog[1]!.textContent.includes('Entered dates'));

    // Return to grid and inspect card 2 -> detail 2 (empty fields).
    detail.$.backButton.click();
    await microtasksFinished();

    cards = getCards(el);
    const card2 = cards[1]!;
    assertEquals(
        'Untitled task',
        card2.shadowRoot.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Running',
        card2.shadowRoot.querySelector('.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: Headless',
        card2.shadowRoot.querySelector('.surface-badge')!.textContent.trim());
    assertFalse(!!card2.shadowRoot.querySelector('.caller-id'));

    await openTask(card2);

    detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals(
        'Headless',
        detail.shadowRoot.querySelector('.surface-badge')!.textContent.trim());
    assertFalse(!!detail.shadowRoot.querySelector('.caller-id'));
    assertFalse(!!detail.shadowRoot.querySelector('.phase'));
    assertFalse(!!detail.shadowRoot.querySelector('.outcome-code'));
    assertFalse(!!detail.shadowRoot.querySelector('.user-request'));
    assertFalse(!!detail.shadowRoot.querySelector('#activityStatus'));
    assertFalse(!!detail.shadowRoot.querySelector('#worklogList'));
    assertTrue(!!detail.shadowRoot.querySelector('#emptyActivity'));

    // Switch to History and inspect card 3 -> detail 3 (no dangling colon).
    el.shadowRoot.querySelector<HTMLButtonElement>('#navHistory')!.click();
    await microtasksFinished();

    cards = getCards(el);
    assertEquals(1, cards.length);
    const card3 = cards[0]!;
    assertEquals(
        'Done',
        card3.shadowRoot.querySelector('.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: None',
        card3.shadowRoot.querySelector('.surface-badge')!.textContent.trim());
    assertEquals(
        'User request (Confirmation)',
        card3.shadowRoot.querySelector('.card-summary')!.textContent.trim());

    await openTask(card3);

    detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals(
        'None',
        detail.shadowRoot.querySelector('.surface-badge')!.textContent.trim());
    const detail3StartTime = detail.shadowRoot.querySelector('.start-time')!;
    assertEquals('N/A', detail3StartTime.textContent.trim());
    assertFalse(detail3StartTime.hasAttribute('datetime'));
    assertFalse(detail3StartTime.hasAttribute('title'));
    const detail3UserRequest = detail.shadowRoot.querySelector('.user-request');
    assertTrue(!!detail3UserRequest);
    assertEquals(
        'User request (Confirmation)', detail3UserRequest.textContent.trim());
    assertEquals(1, detail3UserRequest.querySelectorAll('span').length);

    // A snapshot that still contains the selected task keeps detail open and
    // updates it in place.
    remote.onTasksSnapshot([makeTask({
      id: 13,
      title: 'Updated via snapshot',
      lifecycle: Lifecycle.kFailed,
      surfaceType: SurfaceType.kNone,
    })]);
    await flushLiveEvents();

    detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals(
        'Updated via snapshot',
        detail.shadowRoot.querySelector('#detailTitle')!.textContent.trim());
    assertEquals(
        'Failed',
        detail.shadowRoot.querySelector(
                             '.lifecycle-badge')!.textContent.trim());

    // Second snapshot dropping the selected task replaces the list and exits
    // detail view.
    remote.onTasksSnapshot([makeTask({id: 99, title: 'Replacement task'})]);
    await flushLiveEvents();

    assertFalse(!!getDetail(el));
    el.shadowRoot.querySelector<HTMLButtonElement>('#navNow')!.click();
    await microtasksFinished();
    cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        '#99',
        cards[0]!.shadowRoot.querySelector('.ui-id')!.textContent.trim());
    assertEquals(
        'Replacement task',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());
  });

  test('FormatsAllLifecycleSurfaceTypeAndUserRequestKindValues', async () => {
    const el = await mountApp();

    const lifecycleCases:
        Array<[Lifecycle, string, string, string, 'navNow' | 'navHistory']> = [
          [
            Lifecycle.kStarting,
            'Starting',
            'Task starting',
            'active',
            'navNow',
          ],
          [Lifecycle.kRunning, 'Running', 'Task running', 'active', 'navNow'],
          [Lifecycle.kPaused, 'Paused', 'Task paused', 'paused', 'navNow'],
          [
            Lifecycle.kNeedsUser,
            'Needs you',
            'Waiting for you',
            'attention',
            'navNow',
          ],
          [
            Lifecycle.kUserInControl,
            'User in control',
            'You are in control',
            'paused',
            'navNow',
          ],
          [Lifecycle.kSucceeded, 'Done', 'Task done', 'success', 'navHistory'],
          [Lifecycle.kFailed, 'Failed', 'Task failed', 'error', 'navHistory'],
          [
            Lifecycle.kCancelled,
            'Cancelled',
            'Task cancelled',
            'neutral',
            'navHistory',
          ],
        ];
    const stepTime = new Date('2026-12-10T01:01:00.000Z');
    for (const [lifecycle, expected, expectedHeading, expectedTone, tabId] of
             lifecycleCases) {
      el.shadowRoot.querySelector<HTMLButtonElement>(`#${tabId}`)!.click();
      remote.onTasksSnapshot([
        makeTask({id: 1, lifecycle, worklog: [{time: stepTime, text: 'Step'}]}),
      ]);
      await flushLiveEvents();
      const card = getCards(el)[0]!;
      assertEquals(
          expected,
          card.shadowRoot.querySelector(
                             '.lifecycle-badge')!.textContent.trim());
      assertEquals(
          expectedTone,
          card.shadowRoot.querySelector<HTMLElement>(
                             '.status-inline')!.dataset['tone']);
      const expectedCardIcon =
          lifecycle === Lifecycle.kNeedsUser ? 'tasks-viewer:hourglass' : null;
      const cardIcon =
          card.shadowRoot.querySelector('.status-inline .status-icon');
      assertEquals(
          expectedCardIcon, cardIcon ? cardIcon.getAttribute('icon') : null);
      assertEquals(
          expectedCardIcon === null,
          !!card.shadowRoot.querySelector('.status-inline .status-dot'));
      await openTask(card);
      const detail = getDetail(el)!;
      const activityStatus =
          detail.shadowRoot.querySelector<HTMLElement>('#activityStatus')!;
      assertEquals(expectedTone, activityStatus.dataset['tone']);
      const expectedActivityIcon = lifecycle === Lifecycle.kSucceeded ?
          'cr:check-circle' :
          lifecycle === Lifecycle.kFailed    ? 'cr:error' :
          lifecycle === Lifecycle.kNeedsUser ? 'tasks-viewer:hourglass' :
                                               null;
      const activityIcon = activityStatus.querySelector('.activity-icon');
      assertEquals(
          expectedActivityIcon,
          activityIcon ? activityIcon.getAttribute('icon') : null);
      assertEquals(
          expectedActivityIcon === null,
          !!activityStatus.querySelector('.activity-dot-wrap'));
      assertEquals(
          expectedHeading,
          detail.shadowRoot.querySelector(
                               '#activityStatusLabel')!.textContent.trim());
      assertEquals(
          expectedTone,
          detail.shadowRoot.querySelector<HTMLElement>(
                               '.status-pill')!.dataset['tone']);
      detail.$.backButton.click();
      await microtasksFinished();
    }

    el.shadowRoot.querySelector<HTMLButtonElement>('#navNow')!.click();
    const surfaceCases: Array<[SurfaceType, string]> = [
      [SurfaceType.kNone, 'Surface: None'],
      [SurfaceType.kTab, 'Surface: Tab'],
      [SurfaceType.kHeadless, 'Surface: Headless'],
    ];
    for (const [surfaceType, expected] of surfaceCases) {
      remote.onTasksSnapshot([makeTask({id: 1, surfaceType})]);
      await flushLiveEvents();
      assertEquals(
          expected,
          getCards(el)[0]!.shadowRoot.querySelector(
                                         '.surface-badge')!.textContent.trim());
    }

    const requestCases: Array<[UserRequestKind, string]> = [
      [UserRequestKind.kConfirmation, 'Confirmation'],
      [UserRequestKind.kReply, 'Reply'],
      [UserRequestKind.kActOnPage, 'Act on page'],
      [UserRequestKind.kSignIn, 'Sign in'],
      [UserRequestKind.kOther, 'Other'],
    ];
    for (const [kind, expected] of requestCases) {
      remote.onTasksSnapshot([makeTask({
        id: 1,
        userRequest: {
          id: 1,
          kind,
          title: '',
          message: '',
          options: [],
          allowsFreeText: false,
        },
      })]);
      await flushLiveEvents();
      const card = getCards(el)[0]!;
      assertEquals(
          `User request (${expected})`,
          card.shadowRoot.querySelector('.card-summary')!.textContent.trim());
      await openTask(card);
      const detail = getDetail(el)!;
      assertEquals(
          `User request (${expected})`,
          detail.shadowRoot.querySelector('.user-request')!.textContent.trim());
      detail.$.backButton.click();
      await microtasksFinished();
    }
  });

  test('FormatsValidInvalidAndWindowsEpochTimestamps', async () => {
    const originalDateNow = Date.now;
    const fixedNow = new Date(2026, 5, 15, 16, 0);
    Date.now = () => fixedNow.getTime();
    try {
      const el = await mountApp();
      const today = new Date(2026, 5, 15, 10, 15);
      const yesterday = new Date(2026, 5, 14, 14, 30);
      const earlierSameYear = new Date(2026, 2, 10, 9, 5);
      const worklogValid = new Date(2026, 5, 15, 10, 16, 45);
      const unixEpoch = new Date(0);
      const windowsEpoch = new Date(Date.UTC(1601, 0, 1));

      remote.onTasksSnapshot([
        makeTask({
          id: 1,
          startTime: today,
          worklog: [
            {time: worklogValid, text: 'Valid worklog time'},
            {time: windowsEpoch, text: 'Null worklog time'},
          ],
        }),
        makeTask({id: 2, startTime: yesterday}),
        makeTask({id: 3, startTime: earlierSameYear}),
        makeTask({id: 4, startTime: unixEpoch}),
        makeTask({id: 5, startTime: new Date(NaN)}),
        makeTask({id: 6, startTime: windowsEpoch}),
      ]);
      await flushLiveEvents();

      const readDetailStartTime = async(taskId: number):
          Promise<{iso: string | null, title: string | null, text: string}> => {
            await openTask(getCard(el, taskId));
            const detail = getDetail(el)!;
            const timeEl =
                detail.shadowRoot.querySelector('#detailOverview .start-time')!;
            const iso = timeEl.getAttribute('datetime');
            const title = timeEl.getAttribute('title');
            const text = timeEl.textContent.trim();
            if (taskId === 1) {
              const worklogTimes = detail.shadowRoot.querySelectorAll(
                  '#worklogList .worklog-time');
              assertEquals(2, worklogTimes.length);
              assertEquals(
                  worklogValid.toISOString(),
                  worklogTimes[0]!.getAttribute('datetime'));
              assertEquals(
                  worklogValid.toISOString(),
                  worklogTimes[0]!.getAttribute('title'));
              assertEquals(
                  worklogValid.toLocaleTimeString(
                      undefined,
                      {hour: 'numeric', minute: '2-digit', second: '2-digit'}),
                  worklogTimes[0]!.textContent.trim());
              assertEquals('N/A', worklogTimes[1]!.textContent.trim());
              assertFalse(worklogTimes[1]!.hasAttribute('datetime'));
              assertFalse(worklogTimes[1]!.hasAttribute('title'));
            }
            detail.$.backButton.click();
            await microtasksFinished();
            return {iso, title, text};
          };

      const todayRes = await readDetailStartTime(1);
      assertEquals(today.toISOString(), todayRes.iso);
      assertEquals(today.toISOString(), todayRes.title);
      assertEquals(
          `Today, ${
              today.toLocaleTimeString(
                  undefined, {hour: 'numeric', minute: '2-digit'})}`,
          todayRes.text);
      const yesterdayRes = await readDetailStartTime(2);
      assertEquals(yesterday.toISOString(), yesterdayRes.iso);
      assertEquals(yesterday.toISOString(), yesterdayRes.title);
      assertEquals(
          `Yesterday, ${
              yesterday.toLocaleTimeString(
                  undefined, {hour: 'numeric', minute: '2-digit'})}`,
          yesterdayRes.text);
      const sameYearRes = await readDetailStartTime(3);
      assertEquals(earlierSameYear.toISOString(), sameYearRes.iso);
      assertEquals(earlierSameYear.toISOString(), sameYearRes.title);
      assertEquals(
          earlierSameYear.toLocaleString(undefined, {
            month: 'short',
            day: 'numeric',
            hour: 'numeric',
            minute: '2-digit',
          }),
          sameYearRes.text);
      const unixRes = await readDetailStartTime(4);
      assertEquals('1970-01-01T00:00:00.000Z', unixRes.iso);
      assertEquals('1970-01-01T00:00:00.000Z', unixRes.title);
      assertEquals(
          unixEpoch.toLocaleString(undefined, {
            month: 'short',
            day: 'numeric',
            year: 'numeric',
            hour: 'numeric',
            minute: '2-digit',
          }),
          unixRes.text);
      const nanRes = await readDetailStartTime(5);
      assertEquals(null, nanRes.iso);
      assertEquals(null, nanRes.title);
      assertEquals('N/A', nanRes.text);
      const winRes = await readDetailStartTime(6);
      assertEquals(null, winRes.iso);
      assertEquals(null, winRes.title);
      assertEquals('N/A', winRes.text);
    } finally {
      Date.now = originalDateNow;
    }
  });

  test('HandlesLiveTaskUpdatesLifecycleTransitionAndRemovals', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({
        id: 1,
        title: 'Existing',
        lifecycle: Lifecycle.kStarting,
        surfaceType: SurfaceType.kHeadless,
      }),
    ]);
    await flushLiveEvents();

    assertEquals('1', getNavCount(el, 'navNow'));
    assertEquals('0', getNavCount(el, 'navHistory'));
    let cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        'Starting',
        cards[0]!.shadowRoot.querySelector(
                                '.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: Headless',
        cards[0]!.shadowRoot.querySelector(
                                '.surface-badge')!.textContent.trim());

    // Update existing task in place, including surfaceType promotion.
    remote.onTaskUpdated(makeTask({
      id: 1,
      title: 'Existing',
      lifecycle: Lifecycle.kRunning,
      surfaceType: SurfaceType.kTab,
      worklog: [{
        time: new Date('2026-12-10T01:05:00.000Z'),
        text: 'Working',
      }],
    }));
    await flushLiveEvents();

    cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        'Running',
        cards[0]!.shadowRoot.querySelector(
                                '.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: Tab',
        cards[0]!.shadowRoot.querySelector(
                                '.surface-badge')!.textContent.trim());
    assertEquals(
        'Working',
        cards[0]!.shadowRoot.querySelector(
                                '.card-summary')!.textContent.trim());

    // Insert new task at the front (most recently started first).
    remote.onTaskUpdated(
        makeTask({id: 2, title: 'New task', lifecycle: Lifecycle.kStarting}));
    await flushLiveEvents();

    assertEquals('2', getNavCount(el, 'navNow'));
    cards = getCards(el);
    assertEquals(2, cards.length);
    assertEquals(
        'New task',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Existing',
        cards[1]!.shadowRoot.querySelector('.task-title')!.textContent.trim());

    // Update non-first task (id: 1) in [2, 1]: order stays [2, 1] and repeat()
    // reuses the same <actor-task-card> DOM element.
    const existingCard = cards[1]!;
    remote.onTaskUpdated(makeTask({
      id: 1,
      title: 'Existing',
      lifecycle: Lifecycle.kPaused,
      surfaceType: SurfaceType.kNone,
    }));
    await flushLiveEvents();

    cards = getCards(el);
    assertEquals(2, cards.length);
    assertEquals(existingCard, cards[1]);
    assertEquals(
        'Paused',
        cards[1]!.shadowRoot.querySelector(
                                '.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: None',
        cards[1]!.shadowRoot.querySelector(
                                '.surface-badge')!.textContent.trim());

    // Transition task 1 to Succeeded -> moves from Now to History.
    remote.onTaskUpdated(
        makeTask({id: 1, title: 'Existing', lifecycle: Lifecycle.kSucceeded}));
    await flushLiveEvents();

    assertEquals('1', getNavCount(el, 'navNow'));
    assertEquals('1', getNavCount(el, 'navHistory'));
    cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        'New task',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());

    // Unknown removal ID leaves existing tasks intact.
    remote.onTaskRemoved(999);
    await flushLiveEvents();
    assertEquals('1', getNavCount(el, 'navNow'));
    assertEquals('1', getNavCount(el, 'navHistory'));

    // Remove remaining tasks down to #emptyState.
    remote.onTaskRemoved(2);
    remote.onTaskRemoved(1);
    await flushLiveEvents();

    assertFalse(!!el.shadowRoot.querySelector('#taskList'));
    assertEquals(
        'No actor tasks.',
        el.shadowRoot.querySelector('#emptyState')!.textContent.trim());
  });

  test('CleansUpMojoListenersOnDisconnect', async () => {
    const {callbackRouter} = browserProxyFactory.getInstance();
    const removedIds: number[] = [];
    const originalRemoveListener =
        callbackRouter.removeListener.bind(callbackRouter);
    callbackRouter.removeListener = (id: number): boolean => {
      removedIds.push(id);
      const removed = originalRemoveListener(id);
      assertTrue(removed);
      return removed;
    };

    const el = await mountApp();
    remote.onTasksSnapshot([makeTask({id: 1, title: 'Initial'})]);
    await flushLiveEvents();
    assertEquals(0, removedIds.length);

    el.remove();
    assertEquals(3, removedIds.length);

    callbackRouter.removeListener = originalRemoveListener;

    remote.onTaskUpdated(makeTask({id: 2, title: 'After disconnect'}));
    remote.onTaskRemoved(1);
    await flushLiveEvents();

    const cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        'Initial',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());
  });

  test('SwitchesBetweenNowAndHistoryTabsWithEmptyStates', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([makeTask({id: 1, title: 'Active only'})]);
    await flushLiveEvents();

    const navNow = el.shadowRoot.querySelector<HTMLButtonElement>('#navNow')!;
    const navHistory =
        el.shadowRoot.querySelector<HTMLButtonElement>('#navHistory')!;

    assertEquals('page', navNow.getAttribute('aria-current'));
    assertFalse(navHistory.hasAttribute('aria-current'));
    assertEquals(
        'tasks-viewer:play-circle-filled',
        navNow.querySelector('cr-icon')!.getAttribute('icon'));
    assertEquals(1, getCards(el).length);

    navHistory.click();
    await microtasksFinished();

    assertFalse(navNow.hasAttribute('aria-current'));
    assertEquals('page', navHistory.getAttribute('aria-current'));
    assertEquals(
        'tasks-viewer:play-circle',
        navNow.querySelector('cr-icon')!.getAttribute('icon'));
    assertEquals(
        'History',
        el.shadowRoot.querySelector('#sectionHeading')!.textContent.trim());
    assertEquals(
        'No finished tasks.',
        el.shadowRoot.querySelector('#emptyState')!.textContent.trim());

    // Transition the only task to Failed -> History populates and Now is empty.
    remote.onTaskUpdated(
        makeTask({id: 1, title: 'Now finished', lifecycle: Lifecycle.kFailed}));
    await flushLiveEvents();
    assertEquals(1, getCards(el).length);

    navNow.click();
    await microtasksFinished();
    assertEquals(
        'tasks-viewer:play-circle-filled',
        navNow.querySelector('cr-icon')!.getAttribute('icon'));
    assertEquals(
        'No running tasks.',
        el.shadowRoot.querySelector('#emptyState')!.textContent.trim());
  });

  test('FiltersTasksWithGlobalSearchAndClearsOnTabClick', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({
        id: 10,
        callerId: 'glic-caller',
        title: 'Flight search',
        lifecycle: Lifecycle.kRunning,
        phase: 'checking_fares',
        userRequest: {
          id: 1,
          kind: UserRequestKind.kConfirmation,
          title: '',
          message: 'Approve fare',
          options: [],
          allowsFreeText: false,
        },
        surfaceType: SurfaceType.kTab,
        worklog: [{
          time: new Date('2026-12-10T01:02:00.000Z'),
          text: 'Clicked airline button',
        }],
      }),
      makeTask({
        id: 20,
        callerId: 'mail-caller',
        title: 'Finished receipt',
        lifecycle: Lifecycle.kSucceeded,
        outcomeCode: 'receipt_saved',
        surfaceType: SurfaceType.kNone,
      }),
      makeTask({
        id: 30,
        callerId: 'blank-caller',
        title: '   ',
        lifecycle: Lifecycle.kPaused,
        surfaceType: SurfaceType.kNone,
      }),
    ]);
    await flushLiveEvents();

    const search = el.$.search;
    const navNow = el.shadowRoot.querySelector<HTMLButtonElement>('#navNow')!;

    assertEquals('Search tasks', search.label);
    assertEquals('Clear search', search.clearLabel);
    assertEquals(0, search.searchDelay);

    // Search matches a History task even while Now was active.
    search.setValue('receipt');
    await microtasksFinished();

    assertFalse(navNow.hasAttribute('aria-current'));
    assertEquals(
        'tasks-viewer:play-circle',
        navNow.querySelector('cr-icon')!.getAttribute('icon'));
    assertEquals(
        'Search results (1)',
        el.shadowRoot.querySelector('#sectionHeading')!.textContent.trim());
    let cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        'Finished receipt',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());

    // Search matches the rendered fallback title for untitled tasks.
    search.setValue('untitled');
    await microtasksFinished();
    cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        '#30',
        cards[0]!.shadowRoot.querySelector('.ui-id')!.textContent.trim());

    // Search by callerId, UI ID (#10), lifecycle, SurfaceType (Tab), phase,
    // userRequest kind/message, and worklog text.
    for (const query
             of ['glic-caller',
                 '#10',
                 'Running',
                 'Tab',
                 'checking_fares',
                 'Confirmation',
                 'Approve fare',
                 'airline button',
    ]) {
      search.setValue(query);
      await microtasksFinished();
      cards = getCards(el);
      assertEquals(1, cards.length);
      assertEquals(
          'Flight search',
          cards[0]!.shadowRoot.querySelector(
                                  '.task-title')!.textContent.trim());
    }

    // Lifecycle search also matches History tasks by formatted label.
    search.setValue('Done');
    await microtasksFinished();
    cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        'Finished receipt',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());

    // Trailing whitespace preserved by CrSearchFieldMixinLit is trimmed.
    search.setValue('Flight search   ');
    await microtasksFinished();
    cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        'Flight search',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());

    // Whitespace-only query keeps the active tab instead of entering search.
    search.setValue('   ');
    await microtasksFinished();
    assertEquals('page', navNow.getAttribute('aria-current'));
    assertEquals(
        'Running now',
        el.shadowRoot.querySelector('#sectionHeading')!.textContent.trim());
    assertEquals(2, getCards(el).length);

    // Clearing #search restores the active tab too.
    search.setValue('airline button');
    await microtasksFinished();
    assertFalse(navNow.hasAttribute('aria-current'));
    search.setValue('');
    await microtasksFinished();
    assertEquals('', search.getValue());
    assertEquals('page', navNow.getAttribute('aria-current'));
    assertEquals(
        'Running now',
        el.shadowRoot.querySelector('#sectionHeading')!.textContent.trim());

    // Re-run search, open Detail View, and verify clicking Back preserves it.
    search.setValue('airline button');
    await microtasksFinished();
    await openTask(getCards(el)[0]!);
    assertTrue(!!getDetail(el));

    getDetail(el)!.$.backButton.click();
    await microtasksFinished();
    assertFalse(!!getDetail(el));
    assertEquals('airline button', search.getValue());
    assertEquals(
        'Search results (1)',
        el.shadowRoot.querySelector('#sectionHeading')!.textContent.trim());

    // Typing into #search while Detail View is open closes Detail View.
    await openTask(getCards(el)[0]!);
    assertTrue(!!getDetail(el));

    search.setValue('receipt_saved');
    await microtasksFinished();
    assertFalse(!!getDetail(el));
    cards = getCards(el);
    assertEquals(1, cards.length);
    assertEquals(
        'Finished receipt',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());

    // Search with no matches.
    search.setValue('nonexistent-query');
    await microtasksFinished();
    assertEquals(
        'No matching tasks.',
        el.shadowRoot.querySelector('#emptyState')!.textContent.trim());

    // Clicking a sidebar tab clears the search and restores the tab.
    navNow.click();
    await microtasksFinished();
    assertEquals('', search.getValue());
    assertFalse(search.hasSearchText);
    assertEquals('page', navNow.getAttribute('aria-current'));
    cards = getCards(el);
    assertEquals(2, cards.length);
    assertEquals(
        'Flight search',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Untitled task',
        cards[1]!.shadowRoot.querySelector('.task-title')!.textContent.trim());

    // Native whitespace-only typing keeps the active tab and clears on tab
    // click.
    const input = search.getSearchInput();
    input.value = '   ';
    input.dispatchEvent(new Event('input'));
    await microtasksFinished();
    assertTrue(search.hasSearchText);
    assertEquals('page', navNow.getAttribute('aria-current'));
    navNow.click();
    await microtasksFinished();
    assertEquals('', search.getValue());
    assertFalse(search.hasSearchText);
  });

  test('RendersCardSummaryFallbacks', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({
        id: 29,
        title: '   ',
        callerId: '  ',
        lifecycle: Lifecycle.kNeedsUser,
        phase: '  ',
        outcomeCode: '  ',
        userRequest: {
          id: 1,
          kind: UserRequestKind.kActOnPage,
          title: '',
          message: '   ',
          options: [],
          allowsFreeText: false,
        },
        worklog: [{
          time: new Date('2026-12-10T01:00:00.000Z'),
          text: '  Waiting on page  ',
        }],
      }),
      makeTask({
        id: 30,
        title: 'Trailing empty worklog',
        phase: 'confirming',
        outcomeCode: 'ignored_outcome',
        worklog: [
          {time: new Date('2026-12-10T01:00:00.000Z'), text: 'First step'},
          {time: new Date('2026-12-10T01:01:00.000Z'), text: '   '},
        ],
      }),
      makeTask({
        id: 31,
        title: 'Outcome fallback only',
        phase: '  ',
        outcomeCode: '  user_cancelled  ',
        worklog: [],
      }),
      makeTask({
        id: 32,
        title: 'No summary fields',
        phase: '',
        outcomeCode: '  ',
        worklog: [],
      }),
    ]);
    await flushLiveEvents();

    const cards = getCards(el);
    assertEquals(4, cards.length);
    assertEquals(
        'Untitled task',
        cards[0]!.shadowRoot.querySelector('.task-title')!.textContent.trim());
    assertFalse(!!cards[0]!.shadowRoot.querySelector('.caller-id'));
    assertEquals(
        'Waiting on page',
        cards[0]!.shadowRoot.querySelector(
                                '.card-summary')!.textContent.trim());
    assertEquals(
        'confirming',
        cards[1]!.shadowRoot.querySelector(
                                '.card-summary')!.textContent.trim());
    assertEquals(
        'user_cancelled',
        cards[2]!.shadowRoot.querySelector(
                                '.card-summary')!.textContent.trim());
    assertFalse(!!cards[3]!.shadowRoot.querySelector('.card-summary'));

    await openTask(cards[0]!);
    const detail = getDetail(el)!;
    assertEquals(
        'Untitled task',
        detail.shadowRoot.querySelector('#detailTitle')!.textContent.trim());
    assertFalse(!!detail.shadowRoot.querySelector('.caller-id'));
    assertFalse(!!detail.shadowRoot.querySelector('.phase'));
    assertFalse(!!detail.shadowRoot.querySelector('.outcome-code'));
    assertEquals(
        'User request (Act on page)',
        detail.shadowRoot.querySelector('.user-request')!.textContent.trim());
    assertEquals(
        1, detail.shadowRoot.querySelectorAll('.user-request span').length);
  });

  test('OpensUpdatesAndClosesDetailView', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 5, title: 'Monitor build', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    await openTask(getCard(el, 5));

    let detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals(
        'Running',
        detail.shadowRoot.querySelector(
                             '.lifecycle-badge')!.textContent.trim());

    // Live update while viewing detail updates in place even on completion.
    remote.onTaskUpdated(makeTask({
      id: 5,
      title: 'Monitor build',
      lifecycle: Lifecycle.kSucceeded,
      outcomeCode: 'ok',
    }));
    await flushLiveEvents();

    detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals(
        'Done',
        detail.shadowRoot.querySelector(
                             '.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'ok',
        detail.shadowRoot.querySelector('.outcome-code')!.textContent.trim());

    // Clicking Back closes Detail View and leaves the task under History.
    detail.$.backButton.click();
    await microtasksFinished();
    assertFalse(!!getDetail(el));
    el.shadowRoot.querySelector<HTMLButtonElement>('#navHistory')!.click();
    await microtasksFinished();

    // Re-open detail and remove the selected task -> closes Detail View.
    await openTask(getCard(el, 5));
    assertTrue(!!getDetail(el));
    remote.onTaskRemoved(5);
    await flushLiveEvents();

    assertFalse(!!getDetail(el));
    assertTrue(!!el.shadowRoot.querySelector('#emptyState'));
  });

  test('EscapesHtmlInTaskFields', async () => {
    const el = await mountApp();
    const time = new Date('2026-12-10T01:01:00.000Z');
    remote.onTasksSnapshot([makeTask({
      id: 1,
      callerId: '<span>Caller</span>',
      title: '<b>Injected</b>',
      phase: '<i>Phase</i>',
      outcomeCode: '<em>Done</em>',
      userRequest: {
        id: 1,
        kind: UserRequestKind.kOther,
        title: '',
        message: '<u>Msg</u>',
        options: [],
        allowsFreeText: false,
      },
      worklog: [{time, text: '<script>x</script>'}],
    })]);
    await flushLiveEvents();

    const card = getCards(el)[0]!;
    assertEquals(
        '<b>Injected</b>',
        card.shadowRoot.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        '<span>Caller</span>',
        card.shadowRoot.querySelector('.caller-id')!.textContent.trim());
    assertTrue(
        card.shadowRoot.querySelector('.card-summary')!.textContent.includes(
            '<u>Msg</u>'));

    await openTask(card);

    const detail = getDetail(el)!;
    assertEquals(
        '<b>Injected</b>',
        detail.shadowRoot.querySelector('#detailTitle')!.textContent.trim());
    assertEquals(
        '<span>Caller</span>',
        detail.shadowRoot.querySelector('.caller-id')!.textContent.trim());
    assertTrue(detail.shadowRoot.querySelector('#detailOverview .user-request')!
                   .textContent.includes('<u>Msg</u>'));

    assertEquals(
        '<i>Phase</i>',
        detail.shadowRoot.querySelector(
                             '#detailOverview .phase')!.textContent.trim());
    assertEquals(
        '<em>Done</em>',
        detail.shadowRoot.querySelector('#detailOverview .outcome-code')!
            .textContent.trim());
    assertTrue(detail.shadowRoot.querySelector('#worklogList .worklog-entry')!
                   .textContent.includes('<script>x</script>'));
  });

  test('SkipsRerenderingUnchangedCardsOnTaskUpdate', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 1, title: 'Task 1', lifecycle: Lifecycle.kRunning}),
      makeTask({id: 2, title: 'Task 2', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    const card1 = getCard(el, 1);
    const card2 = getCard(el, 2);

    let card1Renders = 0;
    const originalCard1Render = card1.render.bind(card1);
    card1.render = () => {
      card1Renders++;
      return originalCard1Render();
    };

    let card2Renders = 0;
    const originalCard2Render = card2.render.bind(card2);
    card2.render = () => {
      card2Renders++;
      return originalCard2Render();
    };

    remote.onTaskUpdated(makeTask({
      id: 1,
      title: 'Updated task 1',
      lifecycle: Lifecycle.kRunning,
      worklog: [{
        time: new Date('2026-12-10T01:05:00.000Z'),
        text: 'Updated summary',
      }],
    }));
    await flushLiveEvents();

    assertEquals(card1, getCard(el, 1));
    assertEquals(card2, getCard(el, 2));
    assertEquals(1, card1Renders);
    assertEquals(
        'Updated task 1',
        card1.shadowRoot.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Updated summary',
        card1.shadowRoot.querySelector('.card-summary')!.textContent.trim());
    assertEquals(0, card2Renders);
  });

  test('UpdatesFilteredListWhenReturningFromDetailView', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 1, title: 'Task 1', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    await openTask(getCard(el, 1));
    assertTrue(!!getDetail(el));

    remote.onTaskUpdated(makeTask({
      id: 2,
      title: 'Task 2',
      lifecycle: Lifecycle.kRunning,
    }));
    await flushLiveEvents();

    const detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals('2', getNavCount(el, 'navNow'));

    detail.$.backButton.click();
    await microtasksFinished();

    assertFalse(!!getDetail(el));
    const cards = getCards(el);
    assertEquals(2, cards.length);
    assertEquals(getCard(el, 2), cards[0]);
    assertEquals(getCard(el, 1), cards[1]);
  });

  test('IgnoresNoOpSearchChangedWhileDetailOpen', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 1, title: 'Task 1', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    await openTask(getCard(el, 1));
    assertTrue(!!getDetail(el));

    el.$.search.dispatchEvent(new CustomEvent('search-changed', {detail: ''}));
    await microtasksFinished();

    assertTrue(!!getDetail(el));
  });

  test('ShowsOpenInTabButtonForTabAndActiveHeadlessTasksOnCards', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({
        id: 1,
        title: 'Tab running',
        lifecycle: Lifecycle.kRunning,
        surfaceType: SurfaceType.kTab,
      }),
      makeTask({
        id: 2,
        title: 'Headless running',
        lifecycle: Lifecycle.kRunning,
        surfaceType: SurfaceType.kHeadless,
      }),
      makeTask({
        id: 3,
        title: 'None running',
        lifecycle: Lifecycle.kRunning,
        surfaceType: SurfaceType.kNone,
      }),
      makeTask({
        id: 4,
        title: 'Tab finished',
        lifecycle: Lifecycle.kSucceeded,
        surfaceType: SurfaceType.kTab,
      }),
      makeTask({
        id: 5,
        title: 'Headless finished',
        lifecycle: Lifecycle.kFailed,
        surfaceType: SurfaceType.kHeadless,
      }),
      makeTask({
        id: 6,
        title: 'None finished',
        lifecycle: Lifecycle.kCancelled,
        surfaceType: SurfaceType.kNone,
      }),
    ]);
    await flushLiveEvents();

    const tabCardBtn =
        getCard(el, 1).shadowRoot.querySelector('#openTabButton');
    assertTrue(!!tabCardBtn);
    assertEquals('Open in tab', tabCardBtn.textContent.trim());
    const headlessCardBtn =
        getCard(el, 2).shadowRoot.querySelector('#openTabButton');
    assertTrue(!!headlessCardBtn);
    assertEquals('Open in tab', headlessCardBtn.textContent.trim());
    assertFalse(!!getCard(el, 3).shadowRoot.querySelector('#openTabButton'));

    // Live surface transitions update button presence.
    remote.onTaskUpdated(makeTask({
      id: 1,
      title: 'Tab running',
      lifecycle: Lifecycle.kRunning,
      surfaceType: SurfaceType.kNone,
    }));
    remote.onTaskUpdated(makeTask({
      id: 2,
      title: 'Headless running',
      lifecycle: Lifecycle.kRunning,
      surfaceType: SurfaceType.kTab,
    }));
    remote.onTaskUpdated(makeTask({
      id: 3,
      title: 'None running',
      lifecycle: Lifecycle.kRunning,
      surfaceType: SurfaceType.kHeadless,
    }));
    await flushLiveEvents();

    assertFalse(!!getCard(el, 1).shadowRoot.querySelector('#openTabButton'));
    assertTrue(!!getCard(el, 2).shadowRoot.querySelector('#openTabButton'));
    assertTrue(!!getCard(el, 3).shadowRoot.querySelector('#openTabButton'));

    // Finished tasks in History show the button only for kTab (completed
    // headless tasks cannot be promoted).
    el.shadowRoot.querySelector<HTMLButtonElement>('#navHistory')!.click();
    await microtasksFinished();

    assertTrue(!!getCard(el, 4).shadowRoot.querySelector('#openTabButton'));
    assertFalse(!!getCard(el, 5).shadowRoot.querySelector('#openTabButton'));
    assertFalse(!!getCard(el, 6).shadowRoot.querySelector('#openTabButton'));
  });

  test('CardOpenInTabCallsFocusTabWithoutOpeningDetail', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({
        id: 11,
        title: 'Running in tab',
        lifecycle: Lifecycle.kRunning,
        surfaceType: SurfaceType.kTab,
      }),
      makeTask({
        id: 12,
        title: 'Finished in tab',
        lifecycle: Lifecycle.kSucceeded,
        surfaceType: SurfaceType.kTab,
      }),
    ]);
    await flushLiveEvents();

    const runningCard = getCard(el, 11);
    const runningBtn =
        runningCard.shadowRoot.querySelector<HTMLElement>('#openTabButton');
    assertTrue(!!runningBtn);
    runningBtn.scrollIntoView({block: 'center', inline: 'center'});
    // Probe the padding: the label inside cr-button has its own z-index, so it
    // stays on top even if #openButton::after covers the rest of the button.
    const rect = runningBtn.getBoundingClientRect();
    assertTrue(rect.width > 0 && rect.height > 0);
    assertEquals(
        runningBtn,
        runningCard.shadowRoot.elementFromPoint(
            rect.left + 5, rect.top + rect.height / 2));

    runningBtn.click();
    await microtasksFinished();

    assertEquals(11, await handler.whenCalled('focusTab'));
    assertEquals(1, handler.getCallCount('focusTab'));
    assertFalse(!!getDetail(el));

    // Finished tab task in History also calls focusTab without opening detail.
    el.shadowRoot.querySelector<HTMLButtonElement>('#navHistory')!.click();
    await microtasksFinished();

    handler.resetResolver('focusTab');
    const finishedCard = getCard(el, 12);
    const finishedBtn =
        finishedCard.shadowRoot.querySelector<HTMLElement>('#openTabButton');
    assertTrue(!!finishedBtn);
    finishedBtn.click();
    await microtasksFinished();

    assertEquals(12, await handler.whenCalled('focusTab'));
    assertEquals(1, handler.getCallCount('focusTab'));
    assertFalse(!!getDetail(el));

    // Clicking the card title button still opens detail without calling
    // focusTab.
    handler.reset();
    await openTask(finishedCard);
    assertTrue(!!getDetail(el));
    assertEquals(0, handler.getCallCount('focusTab'));
  });

  test('DetailViewOpenInTabShowsForTabAndActiveHeadlessTasks', async () => {
    const el = await mountApp();
    const longTitle =
        'Book a round-trip flight to Tokyo and compare hotel prices across ' +
        'dates and neighborhoods';
    remote.onTasksSnapshot([
      makeTask({
        id: 21,
        title: longTitle,
        lifecycle: Lifecycle.kRunning,
        surfaceType: SurfaceType.kTab,
      }),
      makeTask({
        id: 22,
        title: 'Headless detail task',
        lifecycle: Lifecycle.kRunning,
        surfaceType: SurfaceType.kHeadless,
      }),
      makeTask({
        id: 23,
        title: 'None finished detail task',
        lifecycle: Lifecycle.kSucceeded,
        surfaceType: SurfaceType.kNone,
      }),
    ]);
    await flushLiveEvents();

    // Open kTab task detail -> button shown, long title stays on the same row
    // as the back button, and clicking calls focusTab while staying in detail
    // view.
    await openTask(getCard(el, 21));
    let detail = getDetail(el);
    assertTrue(!!detail);
    const backRect = detail.$.backButton.getBoundingClientRect();
    const titleEl = detail.shadowRoot.querySelector('#detailTitle');
    assertTrue(!!titleEl);
    const titleRect = titleEl.getBoundingClientRect();
    assertTrue(titleRect.top < backRect.bottom);
    assertTrue(titleRect.bottom > backRect.top);
    let openTabBtn =
        detail.shadowRoot.querySelector<HTMLElement>('#openTabButton');
    assertTrue(!!openTabBtn);
    assertEquals('Open in tab', openTabBtn.textContent.trim());

    openTabBtn.click();
    await microtasksFinished();

    assertEquals(21, await handler.whenCalled('focusTab'));
    assertEquals(1, handler.getCallCount('focusTab'));
    assertTrue(!!getDetail(el));

    // Live surface update hides the button when the tab closes.
    remote.onTaskUpdated(makeTask({
      id: 21,
      title: longTitle,
      lifecycle: Lifecycle.kRunning,
      surfaceType: SurfaceType.kNone,
    }));
    await flushLiveEvents();

    assertFalse(!!detail.shadowRoot.querySelector('#openTabButton'));

    // Re-appearing as kTab (even after task finishes) shows the button again.
    remote.onTaskUpdated(makeTask({
      id: 21,
      title: longTitle,
      lifecycle: Lifecycle.kSucceeded,
      surfaceType: SurfaceType.kTab,
    }));
    await flushLiveEvents();

    handler.resetResolver('focusTab');
    openTabBtn = detail.shadowRoot.querySelector<HTMLElement>('#openTabButton');
    assertTrue(!!openTabBtn);
    openTabBtn.click();
    await microtasksFinished();

    assertEquals(21, await handler.whenCalled('focusTab'));
    assertEquals(1, handler.getCallCount('focusTab'));

    // Open active kHeadless task detail -> Open in tab button shown and calls
    // focusTab to promote the headless surface without leaving detail view.
    detail.$.backButton.click();
    await microtasksFinished();
    await openTask(getCard(el, 22));
    detail = getDetail(el);
    assertTrue(!!detail);
    handler.resetResolver('focusTab');
    openTabBtn = detail.shadowRoot.querySelector<HTMLElement>('#openTabButton');
    assertTrue(!!openTabBtn);
    assertEquals('Open in tab', openTabBtn.textContent.trim());
    openTabBtn.click();
    await microtasksFinished();
    assertEquals(22, await handler.whenCalled('focusTab'));
    assertTrue(!!getDetail(el));

    // Finishing the headless task hides the Open in tab button.
    remote.onTaskUpdated(makeTask({
      id: 22,
      title: 'Headless detail task',
      lifecycle: Lifecycle.kFailed,
      surfaceType: SurfaceType.kHeadless,
    }));
    await flushLiveEvents();
    assertFalse(!!detail.shadowRoot.querySelector('#openTabButton'));

    // Open kNone finished task detail -> no Open in tab button.
    el.shadowRoot.querySelector<HTMLButtonElement>('#navHistory')!.click();
    await microtasksFinished();
    await openTask(getCard(el, 23));
    detail = getDetail(el);
    assertTrue(!!detail);
    assertFalse(!!detail.shadowRoot.querySelector('#openTabButton'));
  });
});

suite('ActorTaskViewerAppFocusTest', () => {
  const harness = registerViewerHarness();
  let remote: TaskListClientRemote;

  setup(() => {
    remote = harness.getRemote();
  });

  const {mountApp, flushLiveEvents, getCard, getDetail, openTask} = harness;

  test('FocusesBackButtonOnOpenAndRestoresOpenerWhenCardExists', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 5, title: 'Monitor build', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    await openTask(getCard(el, 5));

    const detail = getDetail(el);
    assertTrue(!!detail);
    const backButton = detail.$.backButton;
    assertEquals('cr:arrow-back', backButton.getAttribute('iron-icon'));
    assertEquals('Back', backButton.getAttribute('aria-label'));
    assertEquals('Back', backButton.getAttribute('title'));
    assertEquals(detail, el.shadowRoot.activeElement);
    assertEquals(backButton, detail.shadowRoot.activeElement);

    backButton.click();
    await microtasksFinished();

    const opener = getCard(el, 5);
    assertEquals(opener, el.shadowRoot.activeElement);
    assertEquals(opener.$.openButton, opener.shadowRoot.activeElement);
  });

  test('FocusesSectionHeadingWhenOpenerMovedToOtherTab', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 5, title: 'Monitor build', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    await openTask(getCard(el, 5));

    // Task finishes while Detail View is open, so its card moves to History.
    remote.onTaskUpdated(makeTask({
      id: 5,
      title: 'Monitor build',
      lifecycle: Lifecycle.kSucceeded,
    }));
    await flushLiveEvents();

    getDetail(el)!.$.backButton.click();
    await microtasksFinished();

    assertFalse(!!getDetail(el));
    const heading = el.shadowRoot.querySelector('#sectionHeading');
    assertTrue(!!heading);
    assertEquals(heading, el.shadowRoot.activeElement);
  });

  test('FocusesSectionHeadingWhenSelectedTaskRemoved', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 5, title: 'Monitor build', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    await openTask(getCard(el, 5));

    remote.onTaskRemoved(5);
    await flushLiveEvents();

    assertFalse(!!getDetail(el));
    const heading = el.shadowRoot.querySelector('#sectionHeading');
    assertTrue(!!heading);
    assertEquals(heading, el.shadowRoot.activeElement);
  });

  test('KeepsFocusOnClickedSidebarNavButtonFromDetailView', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 5, title: 'Monitor build', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    await openTask(getCard(el, 5));

    const navHistory =
        el.shadowRoot.querySelector<HTMLButtonElement>('#navHistory')!;
    const detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals(detail, el.shadowRoot.activeElement);
    assertEquals(detail.$.backButton, detail.shadowRoot.activeElement);
    navHistory.click();
    await microtasksFinished();

    assertFalse(!!getDetail(el));
    assertEquals(navHistory, el.shadowRoot.activeElement);
  });

  test('KeepsFocusOnSearchInputWhenTypingFromDetailView', async () => {
    const el = await mountApp();
    remote.onTasksSnapshot([
      makeTask({id: 5, title: 'Monitor build', lifecycle: Lifecycle.kRunning}),
    ]);
    await flushLiveEvents();

    await openTask(getCard(el, 5));

    const detail = getDetail(el);
    assertTrue(!!detail);
    assertEquals(detail, el.shadowRoot.activeElement);
    assertEquals(detail.$.backButton, detail.shadowRoot.activeElement);
    const search = el.$.search;
    await search.showAndFocus();
    const searchChanged = eventToPromise('search-changed', search);
    const input = search.getSearchInput();
    input.value = 'Monitor';
    input.dispatchEvent(new Event('input'));
    await searchChanged;
    await microtasksFinished();

    assertFalse(!!getDetail(el));
    assertEquals(search, el.shadowRoot.activeElement);
    assertTrue(search.isSearchFocused());

    // Pressing Escape inside #search while Detail View is open clears the
    // query, closes Detail View, and restores focus to the opener card.
    await openTask(getCard(el, 5));
    assertTrue(!!getDetail(el));

    await search.showAndFocus();
    input.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Escape', bubbles: true}));
    await microtasksFinished();

    assertEquals('', search.getValue());
    assertFalse(search.isSearchFocused());
    assertFalse(!!getDetail(el));
    const opener = getCard(el, 5);
    assertEquals(opener, el.shadowRoot.activeElement);
    assertEquals(opener.$.openButton, opener.shadowRoot.activeElement);
  });
});
