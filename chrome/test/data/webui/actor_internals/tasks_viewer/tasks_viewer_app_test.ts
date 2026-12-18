// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://actor-internals/tasks_viewer/app.js';

import {browserProxyFactory, Lifecycle, SurfaceType, TaskListHandlerRemote, UserRequestKind} from 'chrome://actor-internals/tasks_viewer/actor_task.mojom-webui.js';
import type {Task, TaskListClientRemote} from 'chrome://actor-internals/tasks_viewer/actor_task.mojom-webui.js';
import type {ActorTaskViewerAppElement} from 'chrome://actor-internals/tasks_viewer/app.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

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

suite('ActorTaskViewerAppTest', () => {
  let app: ActorTaskViewerAppElement|null = null;
  let remote: TaskListClientRemote;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const proxy = browserProxyFactory.createForTest(
        TestMock.fromClass(TaskListHandlerRemote));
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

  async function flushLiveEvents(): Promise<void> {
    await remote.$.flushForTesting();
    await microtasksFinished();
  }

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
    assertFalse(!!el.shadowRoot.querySelector('#taskList'));
  });

  test('RendersInitialTasksAndReplacesOnSecondSnapshot', async () => {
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
          kind: UserRequestKind.kSignIn,
          message: 'Please sign in to continue.',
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
          kind: UserRequestKind.kConfirmation,
          message: '',
        },
        startTime: new Date(NaN),
        surfaceType: SurfaceType.kNone,
      }),
    ]);
    await flushLiveEvents();

    let cards = el.shadowRoot.querySelectorAll('article.task-card');
    assertEquals(3, cards.length);

    const card1 = cards[0]!;
    assertEquals('11', card1.querySelector('.ui-id')!.textContent.trim());
    assertEquals(
        'Check flights',
        card1.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Needs user',
        card1.querySelector('.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: Tab',
        card1.querySelector('.surface-badge')!.textContent.trim());
    assertEquals(
        'caller-a', card1.querySelector('.caller-id')!.textContent.trim());
    assertEquals(
        start1.toISOString(),
        card1.querySelector('.start-time')!.textContent.trim());
    assertEquals(
        'awaiting_sign_in', card1.querySelector('.phase')!.textContent.trim());
    assertEquals(
        'partial', card1.querySelector('.outcome-code')!.textContent.trim());
    const userRequestEl = card1.querySelector('.user-request');
    assertTrue(!!userRequestEl);
    assertTrue(userRequestEl.textContent.includes('User request (Sign in):'));
    assertTrue(
        userRequestEl.textContent.includes('Please sign in to continue.'));
    const worklogList = card1.querySelector('ol.worklog-list');
    assertTrue(!!worklogList);
    const worklogEntries = worklogList.querySelectorAll('.worklog-entry');
    assertEquals(2, worklogEntries.length);
    assertTrue(
        worklogEntries[0]!.textContent.includes(worklogTime1.toISOString()));
    assertTrue(worklogEntries[0]!.textContent.includes('Opened airline site'));
    assertTrue(
        worklogEntries[1]!.textContent.includes(worklogTime2.toISOString()));
    assertTrue(worklogEntries[1]!.textContent.includes('Entered dates'));

    const card2 = cards[1]!;
    assertEquals(
        'Untitled task',
        card2.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Running', card2.querySelector('.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: Headless',
        card2.querySelector('.surface-badge')!.textContent.trim());
    assertFalse(!!card2.querySelector('.caller-id'));
    assertFalse(!!card2.querySelector('.phase'));
    assertFalse(!!card2.querySelector('.user-request'));
    assertFalse(!!card2.querySelector('.outcome-code'));
    assertFalse(!!card2.querySelector('.worklog-list'));

    const card3 = cards[2]!;
    assertEquals(
        'Succeeded',
        card3.querySelector('.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: None',
        card3.querySelector('.surface-badge')!.textContent.trim());
    assertEquals('N/A', card3.querySelector('.start-time')!.textContent.trim());
    const card3UserRequestEl = card3.querySelector('.user-request');
    assertTrue(!!card3UserRequestEl);
    assertEquals(
        'User request (Confirmation)', card3UserRequestEl.textContent.trim());
    assertEquals(1, card3UserRequestEl.querySelectorAll('span').length);

    // Second snapshot replaces the entire task list.
    remote.onTasksSnapshot([makeTask({id: 99, title: 'Replacement task'})]);
    await flushLiveEvents();

    cards = el.shadowRoot.querySelectorAll('article.task-card');
    assertEquals(1, cards.length);
    assertEquals('99', cards[0]!.querySelector('.ui-id')!.textContent.trim());
    assertEquals(
        'Replacement task',
        cards[0]!.querySelector('.task-title')!.textContent.trim());
  });

  test('FormatsAllLifecycleSurfaceTypeAndUserRequestKindValues', async () => {
    const el = await mountApp();

    const lifecycleCases: Array<[Lifecycle, string]> = [
      [Lifecycle.kStarting, 'Starting'],
      [Lifecycle.kRunning, 'Running'],
      [Lifecycle.kPaused, 'Paused'],
      [Lifecycle.kNeedsUser, 'Needs user'],
      [Lifecycle.kUserInControl, 'User in control'],
      [Lifecycle.kSucceeded, 'Succeeded'],
      [Lifecycle.kFailed, 'Failed'],
      [Lifecycle.kCancelled, 'Cancelled'],
    ];
    for (const [lifecycle, expected] of lifecycleCases) {
      remote.onTasksSnapshot([makeTask({id: 1, lifecycle})]);
      await flushLiveEvents();
      assertEquals(
          expected,
          el.shadowRoot.querySelector('.lifecycle-badge')!.textContent.trim());
    }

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
          el.shadowRoot.querySelector('.surface-badge')!.textContent.trim());
    }

    const requestCases: Array<[UserRequestKind, string]> = [
      [UserRequestKind.kConfirmation, 'Confirmation'],
      [UserRequestKind.kReply, 'Reply'],
      [UserRequestKind.kActOnPage, 'Act on page'],
      [UserRequestKind.kSignIn, 'Sign in'],
      [UserRequestKind.kOther, 'Other'],
    ];
    for (const [kind, expected] of requestCases) {
      remote.onTasksSnapshot(
          [makeTask({id: 1, userRequest: {kind, message: ''}})]);
      await flushLiveEvents();
      assertEquals(
          `User request (${expected})`,
          el.shadowRoot.querySelector('.user-request')!.textContent.trim());
    }
  });

  test('FormatsValidInvalidAndWindowsEpochTimestamps', async () => {
    const el = await mountApp();
    const valid = new Date('2026-12-16T12:34:56.789Z');
    const unixEpoch = new Date(0);
    const windowsEpoch = new Date(Date.UTC(1601, 0, 1));

    remote.onTasksSnapshot([
      makeTask({
        id: 1,
        startTime: valid,
        worklog: [{time: windowsEpoch, text: 'Null worklog time'}],
      }),
      makeTask({id: 2, startTime: unixEpoch}),
      makeTask({id: 3, startTime: new Date(NaN)}),
      makeTask({id: 4, startTime: windowsEpoch}),
    ]);
    await flushLiveEvents();

    const times = el.shadowRoot.querySelectorAll('.start-time');
    assertEquals(4, times.length);
    assertEquals(valid.toISOString(), times[0]!.textContent.trim());
    assertEquals('1970-01-01T00:00:00.000Z', times[1]!.textContent.trim());
    assertEquals('N/A', times[2]!.textContent.trim());
    assertEquals('N/A', times[3]!.textContent.trim());
    assertEquals(
        'N/A',
        el.shadowRoot.querySelector('.worklog-time')!.textContent.trim());
  });

  test('HandlesLiveTaskUpdatesAndRemovals', async () => {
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

    let cards = el.shadowRoot.querySelectorAll('.task-card');
    assertEquals(1, cards.length);
    assertEquals(
        'Starting',
        cards[0]!.querySelector('.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: Headless',
        cards[0]!.querySelector('.surface-badge')!.textContent.trim());

    // Update existing task in place, including surfaceType promotion.
    remote.onTaskUpdated(makeTask({
      id: 1,
      title: 'Existing',
      lifecycle: Lifecycle.kRunning,
      surfaceType: SurfaceType.kTab,
      worklog: [{
        time: new Date('2026-12-10T01:05:00.000Z'),
        text: 'Promoted to tab',
      }],
    }));
    await flushLiveEvents();

    cards = el.shadowRoot.querySelectorAll('.task-card');
    assertEquals(1, cards.length);
    assertEquals(
        'Running',
        cards[0]!.querySelector('.lifecycle-badge')!.textContent.trim());
    assertEquals(
        'Surface: Tab',
        cards[0]!.querySelector('.surface-badge')!.textContent.trim());
    assertEquals(1, cards[0]!.querySelectorAll('.worklog-entry').length);

    // Prepend new task to front.
    remote.onTaskUpdated(
        makeTask({id: 2, title: 'New task', lifecycle: Lifecycle.kStarting}));
    await flushLiveEvents();

    cards = el.shadowRoot.querySelectorAll('.task-card');
    assertEquals(2, cards.length);
    assertEquals(
        'New task', cards[0]!.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Existing', cards[1]!.querySelector('.task-title')!.textContent.trim());

    // Update non-first task (id: 1) in [2, 1]: order stays [2, 1] and repeat()
    // reuses the same <article> DOM element.
    const existingArticle = cards[1]!;
    remote.onTaskUpdated(makeTask({
      id: 1,
      title: 'Existing',
      lifecycle: Lifecycle.kSucceeded,
      surfaceType: SurfaceType.kNone,
    }));
    await flushLiveEvents();

    cards = el.shadowRoot.querySelectorAll('.task-card');
    assertEquals(2, cards.length);
    assertEquals(existingArticle, cards[1]);
    assertEquals(
        'New task', cards[0]!.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Existing', cards[1]!.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        'Succeeded',
        cards[1]!.querySelector('.lifecycle-badge')!.textContent.trim());

    // Unknown removal ID leaves existing cards intact.
    remote.onTaskRemoved(999);
    await flushLiveEvents();
    assertEquals(2, el.shadowRoot.querySelectorAll('.task-card').length);

    // Remove first task, then second task to return to empty state.
    remote.onTaskRemoved(2);
    await flushLiveEvents();
    cards = el.shadowRoot.querySelectorAll('.task-card');
    assertEquals(1, cards.length);
    assertEquals(
        'Existing', cards[0]!.querySelector('.task-title')!.textContent.trim());

    remote.onTaskRemoved(1);
    await flushLiveEvents();
    assertFalse(!!el.shadowRoot.querySelector('#taskList'));
    assertTrue(!!el.shadowRoot.querySelector('#emptyState'));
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

    const cards = el.shadowRoot.querySelectorAll('.task-card');
    assertEquals(1, cards.length);
    assertEquals(
        'Initial', cards[0]!.querySelector('.task-title')!.textContent.trim());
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
      userRequest: {kind: UserRequestKind.kOther, message: '<u>Msg</u>'},
      worklog: [{time, text: '<script>x</script>'}],
    })]);
    await flushLiveEvents();

    assertEquals(
        '<b>Injected</b>',
        el.shadowRoot.querySelector('.task-title')!.textContent.trim());
    assertEquals(
        '<span>Caller</span>',
        el.shadowRoot.querySelector('.caller-id')!.textContent.trim());
    assertEquals(
        '<i>Phase</i>',
        el.shadowRoot.querySelector('.phase')!.textContent.trim());
    assertEquals(
        '<em>Done</em>',
        el.shadowRoot.querySelector('.outcome-code')!.textContent.trim());
    assertTrue(
        el.shadowRoot.querySelector('.user-request')!.textContent.includes(
            '<u>Msg</u>'));
    assertTrue(
        el.shadowRoot.querySelector('.worklog-entry')!.textContent.includes(
            '<script>x</script>'));
  });
});
