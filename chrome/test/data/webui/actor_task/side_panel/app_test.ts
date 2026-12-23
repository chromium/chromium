// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://actor-task-side-panel/app.js';

import type {Task, TaskListClientRemote} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import {browserProxyFactory as taskListBrowserProxyFactory, Lifecycle, SurfaceType, TaskListHandlerRemote} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import {browserProxyFactory as sidePanelBrowserProxyFactory, PageHandlerRemote} from 'chrome://actor-task-side-panel/actor_task_side_panel.mojom-webui.js';
import type {ActorTaskAppElement} from 'chrome://actor-task-side-panel/app.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

function createTask(overrides: Partial<Task> = {}): Task {
  return {
    id: 1,
    callerId: '',
    title: 'Book a flight',
    lifecycle: Lifecycle.kRunning,
    phase: null,
    userRequest: null,
    outcomeCode: null,
    worklog: [],
    startTime: new Date(1000),
    allowedControls: {
      stop: true,
      pause: false,
      takeOver: false,
      resume: false,
    },
    surfaceType: SurfaceType.kNone,
    ...overrides,
  };
}

suite('ActorTaskSidePanelAppTest', () => {
  let app: ActorTaskAppElement;
  let sidePanelHandler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let taskListHandler: TestMock<TaskListHandlerRemote>&TaskListHandlerRemote;
  let taskListRemote: TaskListClientRemote;
  let defaultTitle: string;

  function getTitle(): string {
    const titleEl = app.shadowRoot.querySelector<HTMLElement>('#title');
    assertTrue(!!titleEl);
    return titleEl.textContent.trim();
  }

  setup(async () => {
    sidePanelHandler = TestMock.fromClass(PageHandlerRemote);
    sidePanelBrowserProxyFactory.setInstance({handler: sidePanelHandler});

    taskListHandler = TestMock.fromClass(TaskListHandlerRemote);
    const {instance, remote} =
        taskListBrowserProxyFactory.createForTest(taskListHandler);
    taskListBrowserProxyFactory.setInstance(instance);
    taskListRemote = remote;

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    app = document.createElement('actor-task-app');
    document.body.appendChild(app);
    await microtasksFinished();
    defaultTitle = getTitle();
  });

  test('calls showUI on connect and renders default title', async () => {
    await sidePanelHandler.whenCalled('showUI');
    assertEquals(1, sidePanelHandler.getCallCount('showUI'));
    assertNotEquals('', defaultTitle);
    assertFalse(defaultTitle.includes('$i18n'));
  });

  test(
      'renders newest task title from snapshot and clears on empty',
      async () => {
        taskListRemote.onTasksSnapshot([
          createTask(
              {id: 2, title: 'Order groceries', startTime: new Date(2000)}),
          createTask(
              {id: 1, title: 'Book a flight', startTime: new Date(1000)}),
        ]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals('Order groceries', getTitle());

        taskListRemote.onTasksSnapshot([
          createTask({id: 3, title: 'Book a hotel', startTime: new Date(3000)}),
        ]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals('Book a hotel', getTitle());

        taskListRemote.onTasksSnapshot([]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(defaultTitle, getTitle());
      });

  test('updates current task on update and ignores other tasks', async () => {
    taskListRemote.onTasksSnapshot([]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(defaultTitle, getTitle());

    // When no task is shown yet, the first update becomes the current task.
    taskListRemote.onTaskUpdated(
        createTask({id: 1, title: 'Book a flight', startTime: new Date(1000)}));
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a flight', getTitle());

    taskListRemote.onTaskUpdated(
        createTask({id: 1, title: 'Book a hotel', startTime: new Date(1000)}));
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a hotel', getTitle());

    // Another task arriving later must not replace the current task.
    taskListRemote.onTaskUpdated(createTask(
        {id: 2, title: 'Order groceries', startTime: new Date(2000)}));
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a hotel', getTitle());
  });

  test('falls back to default title when current task is removed', async () => {
    taskListRemote.onTasksSnapshot([
      createTask({id: 3, title: 'Order groceries', startTime: new Date(3000)}),
      createTask({id: 2, title: 'Book a hotel', startTime: new Date(2000)}),
      createTask({id: 1, title: 'Book a flight', startTime: new Date(1000)}),
    ]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Order groceries', getTitle());

    // Removing another task leaves the current task unchanged.
    taskListRemote.onTaskRemoved(1);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Order groceries', getTitle());

    // Removing the current task while another task (id 2) still exists falls
    // back to the default title instead of switching to that task.
    taskListRemote.onTaskRemoved(3);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(defaultTitle, getTitle());
  });

  test(
      'falls back to default title when current task has empty title',
      async () => {
        taskListRemote.onTasksSnapshot([
          createTask(
              {id: 1, title: 'Book a flight', startTime: new Date(1000)}),
        ]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals('Book a flight', getTitle());

        taskListRemote.onTaskUpdated(
            createTask({id: 1, title: '', startTime: new Date(1000)}));
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(defaultTitle, getTitle());
      });

  test('clicking close button calls closeUI', async () => {
    const closeButton =
        app.shadowRoot.querySelector<HTMLElement>('#closeButton');
    assertTrue(!!closeButton);
    const ariaLabel = closeButton.getAttribute('aria-label') ?? '';
    const title = closeButton.getAttribute('title') ?? '';
    assertNotEquals('', ariaLabel);
    assertFalse(ariaLabel.includes('$i18n'));
    assertEquals(ariaLabel, title);
    closeButton.click();
    await sidePanelHandler.whenCalled('closeUI');
    assertEquals(1, sidePanelHandler.getCallCount('closeUI'));
  });

  test('shows empty state when no task is active', async () => {
    // Empty state stays hidden until the initial snapshot arrives to avoid
    // flashing "No active tasks" when opening for an active task.
    assertEquals(null, app.shadowRoot.querySelector('#emptyState'));
    assertEquals(null, app.shadowRoot.querySelector('#status'));
    assertEquals(null, app.shadowRoot.querySelector('#footer'));

    taskListRemote.onTasksSnapshot([]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    const emptyState = app.shadowRoot.querySelector<HTMLElement>('#emptyState');
    assertTrue(!!emptyState);
    const expectedEmpty = loadTimeData.getString('emptyState');
    assertNotEquals('', expectedEmpty);
    assertEquals(expectedEmpty, emptyState.textContent.trim());
    assertEquals(null, app.shadowRoot.querySelector('#status'));
    assertEquals(null, app.shadowRoot.querySelector('#footer'));

    taskListRemote.onTasksSnapshot([createTask({id: 1})]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(null, app.shadowRoot.querySelector('#emptyState'));
    assertNotEquals(null, app.shadowRoot.querySelector('#status'));
    assertNotEquals(null, app.shadowRoot.querySelector('#footer'));

    taskListRemote.onTaskRemoved(1);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertNotEquals(null, app.shadowRoot.querySelector('#emptyState'));
    assertEquals(null, app.shadowRoot.querySelector('#status'));
    assertEquals(null, app.shadowRoot.querySelector('#footer'));
  });

  test('renders expected status text for every lifecycle state', async () => {
    const cases: Array<[Lifecycle, string]> = [
      [Lifecycle.kStarting, 'statusStarting'],
      [Lifecycle.kRunning, 'statusRunning'],
      [Lifecycle.kPaused, 'statusPaused'],
      [Lifecycle.kNeedsUser, 'statusNeedsUser'],
      [Lifecycle.kUserInControl, 'statusUserInControl'],
      [Lifecycle.kSucceeded, 'statusSucceeded'],
      [Lifecycle.kFailed, 'statusFailed'],
      [Lifecycle.kCancelled, 'statusCancelled'],
    ];
    for (const [lifecycle, stringKey] of cases) {
      taskListRemote.onTasksSnapshot([createTask({id: 1, lifecycle})]);
      await taskListRemote.$.flushForTesting();
      await microtasksFinished();
      const statusEl = app.shadowRoot.querySelector<HTMLElement>('#status');
      assertTrue(!!statusEl);
      const expected = loadTimeData.getString(stringKey);
      assertNotEquals('', expected);
      assertEquals(expected, statusEl.textContent.trim());
    }
  });

  test(
      'renders allowed controls in fixed order and dispatches actions',
      async () => {
        taskListRemote.onTasksSnapshot([createTask({
          id: 7,
          allowedControls: {
            stop: true,
            pause: true,
            takeOver: true,
            resume: true,
          },
        })]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();

        const buttons = Array.from(
            app.shadowRoot.querySelectorAll<HTMLElement>('#footer cr-button'));
        const expectedButtons: Array<[string, string]> = [
          ['pauseButton', 'controlPause'],
          ['takeOverButton', 'controlTakeOver'],
          ['resumeButton', 'controlResume'],
          ['stopButton', 'controlStop'],
        ];
        assertDeepEquals(
            expectedButtons.map(([id]) => id),
            buttons.map(button => button.id));
        for (let i = 0; i < expectedButtons.length; ++i) {
          const expectedLabel = loadTimeData.getString(expectedButtons[i]![1]);
          assertNotEquals('', expectedLabel);
          assertEquals(expectedLabel, buttons[i]!.textContent.trim());
        }

        buttons[0]!.click();
        assertEquals(7, await taskListHandler.whenCalled('pause'));
        buttons[1]!.click();
        assertEquals(7, await taskListHandler.whenCalled('takeOver'));
        buttons[2]!.click();
        assertEquals(7, await taskListHandler.whenCalled('resume'));
        buttons[3]!.click();
        assertEquals(7, await taskListHandler.whenCalled('stop'));
      });

  test(
      'hides disallowed controls and omits footer when none allowed',
      async () => {
        taskListRemote.onTasksSnapshot([createTask({
          id: 3,
          allowedControls: {
            stop: true,
            pause: false,
            takeOver: true,
            resume: false,
          },
        })]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();

        let buttons = Array.from(
            app.shadowRoot.querySelectorAll<HTMLElement>('#footer cr-button'));
        assertDeepEquals(
            ['takeOverButton', 'stopButton'], buttons.map(button => button.id));

        taskListRemote.onTaskUpdated(createTask({
          id: 3,
          allowedControls: {
            stop: false,
            pause: true,
            takeOver: false,
            resume: true,
          },
        }));
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();

        buttons = Array.from(
            app.shadowRoot.querySelectorAll<HTMLElement>('#footer cr-button'));
        assertDeepEquals(
            ['pauseButton', 'resumeButton'], buttons.map(button => button.id));

        const singleControls: Array<[keyof Task['allowedControls'], string]> = [
          ['pause', 'pauseButton'],
          ['takeOver', 'takeOverButton'],
          ['resume', 'resumeButton'],
          ['stop', 'stopButton'],
        ];
        for (const [control, buttonId] of singleControls) {
          taskListRemote.onTaskUpdated(createTask({
            id: 3,
            allowedControls: {
              stop: false,
              pause: false,
              takeOver: false,
              resume: false,
              [control]: true,
            },
          }));
          await taskListRemote.$.flushForTesting();
          await microtasksFinished();
          buttons = Array.from(app.shadowRoot.querySelectorAll<HTMLElement>(
              '#footer cr-button'));
          assertDeepEquals([buttonId], buttons.map(button => button.id));
        }

        taskListRemote.onTaskUpdated(createTask({
          id: 3,
          lifecycle: Lifecycle.kSucceeded,
          allowedControls: {
            stop: false,
            pause: false,
            takeOver: false,
            resume: false,
          },
        }));
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(null, app.shadowRoot.querySelector('#footer'));
      });

  test('shows footer hint only while task is running', async () => {
    taskListRemote.onTasksSnapshot([
      createTask({
        id: 1,
        lifecycle: Lifecycle.kRunning,
        allowedControls: {
          stop: true,
          pause: true,
          takeOver: false,
          resume: false,
        },
      }),
    ]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(
        loadTimeData.getString('footerHint'),
        app.shadowRoot.querySelector('#footerHint')?.textContent.trim());

    taskListRemote.onTaskUpdated(createTask({
      id: 1,
      lifecycle: Lifecycle.kNeedsUser,
      allowedControls: {
        stop: true,
        pause: false,
        takeOver: true,
        resume: true,
      },
    }));
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(null, app.shadowRoot.querySelector('#footerHint'));
  });

  test('unregisters task list listeners on disconnect', async () => {
    taskListRemote.onTasksSnapshot([
      createTask({id: 1, title: 'Book a flight', startTime: new Date(1000)}),
    ]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a flight', getTitle());

    app.remove();
    taskListRemote.onTaskUpdated(createTask(
        {id: 1, title: 'After disconnect', startTime: new Date(1000)}));
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a flight', getTitle());
  });
});
