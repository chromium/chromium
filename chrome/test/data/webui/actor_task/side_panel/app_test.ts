// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://actor-task-side-panel/app.js';

import type {Task, TaskListClientRemote} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import {browserProxyFactory as taskListBrowserProxyFactory, Lifecycle, SurfaceType, TaskListHandlerRemote} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import {browserProxyFactory as sidePanelBrowserProxyFactory, PageHandlerRemote} from 'chrome://actor-task-side-panel/actor_task_side_panel.mojom-webui.js';
import type {ActorTaskAppElement} from 'chrome://actor-task-side-panel/app.js';
import {assertEquals, assertFalse, assertNotEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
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

    const taskListHandler = TestMock.fromClass(TaskListHandlerRemote);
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
