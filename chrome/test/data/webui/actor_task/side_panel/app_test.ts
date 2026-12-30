// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://actor-task-side-panel/app.js';

import type {Task, TaskListClientRemote, UserRequest} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import {browserProxyFactory as taskListBrowserProxyFactory, Lifecycle, SurfaceType, TaskListHandlerRemote, UserRequestKind} from 'chrome://actor-task-side-panel/actor_task/shared/actor_task.mojom-webui.js';
import type {PageRemote} from 'chrome://actor-task-side-panel/actor_task_side_panel.mojom-webui.js';
import {browserProxyFactory as sidePanelBrowserProxyFactory, PageHandlerRemote} from 'chrome://actor-task-side-panel/actor_task_side_panel.mojom-webui.js';
import type {ActorTaskAppElement} from 'chrome://actor-task-side-panel/app.js';
import type {ActorTaskPromptCardElement} from 'chrome://actor-task-side-panel/prompt_card.js';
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

function createUserRequest(overrides: Partial<UserRequest> = {}): UserRequest {
  return {
    id: 1,
    kind: UserRequestKind.kConfirmation,
    title: 'Confirm action',
    message: 'Approve submitting the updated password?',
    options: [],
    allowsFreeText: false,
    ...overrides,
  };
}

suite('ActorTaskSidePanelAppTest', () => {
  let app: ActorTaskAppElement;
  let sidePanelHandler: TestMock<PageHandlerRemote>&PageHandlerRemote;
  let sidePanelRemote: PageRemote;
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
    const sidePanelProxy =
        sidePanelBrowserProxyFactory.createForTest(sidePanelHandler);
    sidePanelBrowserProxyFactory.setInstance(sidePanelProxy.instance);
    sidePanelRemote = sidePanelProxy.remote;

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

  test('switches displayed task when selected task changes', async () => {
    taskListRemote.onTasksSnapshot([
      createTask({id: 2, title: 'Order groceries', startTime: new Date(2000)}),
      createTask({id: 1, title: 'Book a flight', startTime: new Date(1000)}),
    ]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Order groceries', getTitle());

    sidePanelRemote.onSelectedTaskChanged(1);
    await sidePanelRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a flight', getTitle());

    // Updating the unselected task keeps the selected task displayed.
    taskListRemote.onTaskUpdated(createTask(
        {id: 2, title: 'Order vegetables', startTime: new Date(2000)}));
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a flight', getTitle());

    // Switching back to task 2 shows its latest updated state.
    sidePanelRemote.onSelectedTaskChanged(2);
    await sidePanelRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Order vegetables', getTitle());
  });

  test(
      'applies selected task when selection arrives before snapshot',
      async () => {
        sidePanelRemote.onSelectedTaskChanged(1);
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(defaultTitle, getTitle());

        taskListRemote.onTasksSnapshot([
          createTask(
              {id: 2, title: 'Order groceries', startTime: new Date(2000)}),
          createTask(
              {id: 1, title: 'Book a flight', startTime: new Date(1000)}),
        ]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals('Book a flight', getTitle());
      });

  test(
      'adds new task via onTaskUpdated and falls back on null selection',
      async () => {
        taskListRemote.onTasksSnapshot([
          createTask({
            id: 1,
            title: 'Book a flight',
            lifecycle: Lifecycle.kNeedsUser,
            startTime: new Date(1000),
          }),
        ]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals('Book a flight', getTitle());

        // Selection arrives before the new task update; once onTaskUpdated adds
        // task 5, the panel switches to it.
        sidePanelRemote.onSelectedTaskChanged(5);
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals('Book a flight', getTitle());

        taskListRemote.onTaskUpdated(createTask({
          id: 5,
          title: 'Order groceries',
          lifecycle: Lifecycle.kRunning,
          startTime: new Date(2000),
        }));
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals('Order groceries', getTitle());

        // Clearing selection with null falls back by priority to the kNeedsUser
        // task.
        sidePanelRemote.onSelectedTaskChanged(null);
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals('Book a flight', getTitle());
      });

  test('falls back by priority when selected task is removed', async () => {
    taskListRemote.onTasksSnapshot([
      createTask({
        id: 3,
        title: 'Order groceries',
        lifecycle: Lifecycle.kRunning,
        startTime: new Date(3000),
      }),
      createTask({
        id: 2,
        title: 'Book a hotel',
        lifecycle: Lifecycle.kNeedsUser,
        startTime: new Date(2000),
      }),
      createTask({
        id: 1,
        title: 'Book a flight',
        lifecycle: Lifecycle.kSucceeded,
        startTime: new Date(1000),
      }),
    ]);
    sidePanelRemote.onSelectedTaskChanged(3);
    await taskListRemote.$.flushForTesting();
    await sidePanelRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Order groceries', getTitle());

    // Removing another task leaves the selected task unchanged.
    taskListRemote.onTaskRemoved(1);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Order groceries', getTitle());

    // Removing the selected task falls back to the remaining kNeedsUser task.
    taskListRemote.onTaskRemoved(3);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a hotel', getTitle());

    // Removing the last task clears the displayed task.
    taskListRemote.onTaskRemoved(2);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(defaultTitle, getTitle());
  });

  test('fallback prefers needs-user then active then finished', async () => {
    taskListRemote.onTasksSnapshot([
      createTask({
        id: 3,
        title: 'Finished newest',
        lifecycle: Lifecycle.kSucceeded,
        startTime: new Date(3000),
      }),
      createTask({
        id: 2,
        title: 'Running task',
        lifecycle: Lifecycle.kRunning,
        startTime: new Date(2000),
      }),
      createTask({
        id: 1,
        title: 'Needs user oldest',
        lifecycle: Lifecycle.kNeedsUser,
        startTime: new Date(1000),
      }),
    ]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Needs user oldest', getTitle());

    taskListRemote.onTaskRemoved(1);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Running task', getTitle());

    taskListRemote.onTaskRemoved(2);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Finished newest', getTitle());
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

  test(
      'renders confirmation card and forwards answer to task list handler',
      async () => {
        taskListRemote.onTasksSnapshot([createTask({
          id: 4,
          lifecycle: Lifecycle.kNeedsUser,
          userRequest: createUserRequest({id: 11}),
        })]);
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();

        const card = app.shadowRoot.querySelector<ActorTaskPromptCardElement>(
            'actor-task-prompt-card');
        assertTrue(!!card);

        const approveButton =
            card.shadowRoot.querySelector<HTMLButtonElement>('#approveButton');
        assertTrue(!!approveButton);
        approveButton.click();

        const [taskId, response] =
            await taskListHandler.whenCalled('answerUserRequest');
        assertEquals(4, taskId);
        assertDeepEquals(
            {
              requestId: 11,
              data: {
                confirmation: {
                  approval: {selectedOptionIndex: null},
                },
              },
            },
            response);
      });

  test('hides confirmation card when task resumes', async () => {
    taskListRemote.onTasksSnapshot([createTask({
      id: 4,
      lifecycle: Lifecycle.kNeedsUser,
      userRequest: createUserRequest({id: 11}),
    })]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertTrue(!!app.shadowRoot.querySelector('actor-task-prompt-card'));

    taskListRemote.onTaskUpdated(createTask({
      id: 4,
      lifecycle: Lifecycle.kRunning,
      userRequest: null,
    }));
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(null, app.shadowRoot.querySelector('actor-task-prompt-card'));
  });

  test(
      'keeps answered prompt disabled across task switch unmount and remount',
      async () => {
        const promptTask = createTask({
          id: 4,
          lifecycle: Lifecycle.kNeedsUser,
          userRequest: createUserRequest({id: 19}),
        });
        const runningTask = createTask({
          id: 5,
          lifecycle: Lifecycle.kRunning,
          userRequest: null,
        });
        taskListRemote.onTasksSnapshot([promptTask, runningTask]);
        sidePanelRemote.onSelectedTaskChanged(4);
        await taskListRemote.$.flushForTesting();
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();

        let card = app.shadowRoot.querySelector<ActorTaskPromptCardElement>(
            'actor-task-prompt-card');
        assertTrue(!!card);
        card.shadowRoot.querySelector<HTMLButtonElement>('#approveButton')!
            .click();
        await taskListHandler.whenCalled('answerUserRequest');
        assertEquals(1, taskListHandler.getCallCount('answerUserRequest'));

        // Switch away to a running task (unmounts the prompt card) and back.
        sidePanelRemote.onSelectedTaskChanged(5);
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            null, app.shadowRoot.querySelector('actor-task-prompt-card'));

        sidePanelRemote.onSelectedTaskChanged(4);
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();
        card = app.shadowRoot.querySelector<ActorTaskPromptCardElement>(
            'actor-task-prompt-card');
        assertTrue(!!card);
        const approveButton =
            card.shadowRoot.querySelector<HTMLButtonElement>('#approveButton');
        assertTrue(!!approveButton);
        assertTrue(approveButton.disabled);
        approveButton.click();
        assertEquals(1, taskListHandler.getCallCount('answerUserRequest'));
      });

  test('renders sign-in option card and forwards selection', async () => {
    taskListRemote.onTasksSnapshot([createTask({
      id: 8,
      lifecycle: Lifecycle.kNeedsUser,
      userRequest: createUserRequest({
        id: 21,
        kind: UserRequestKind.kSignIn,
        title: 'Sign in',
        options: ['alex@example.com', 'alex.work@example.com'],
      }),
    })]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();

    const card = app.shadowRoot.querySelector<ActorTaskPromptCardElement>(
        'actor-task-prompt-card');
    assertTrue(!!card);

    const optionButtons = Array.from(
        card.shadowRoot.querySelectorAll<HTMLButtonElement>('.option-button'));
    assertEquals(2, optionButtons.length);
    optionButtons[1]!.click();

    const [taskId, response] =
        await taskListHandler.whenCalled('answerUserRequest');
    assertEquals(8, taskId);
    assertDeepEquals(
        {
          requestId: 21,
          data: {signIn: {approval: {selectedOptionIndex: 1}}},
        },
        response);
  });

  test('renders reply prompt card and forwards free-text answer', async () => {
    taskListRemote.onTasksSnapshot([createTask({
      id: 8,
      lifecycle: Lifecycle.kNeedsUser,
      userRequest: createUserRequest({
        id: 22,
        kind: UserRequestKind.kReply,
        title: 'Address',
        options: ['Home'],
        allowsFreeText: true,
      }),
    })]);
    await taskListRemote.$.flushForTesting();
    await microtasksFinished();

    const card = app.shadowRoot.querySelector<ActorTaskPromptCardElement>(
        'actor-task-prompt-card');
    assertTrue(!!card);
    const input =
        card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
    assertTrue(!!input);
    input.value = 'Side gate';
    input.dispatchEvent(new Event('input'));
    await microtasksFinished();
    card.shadowRoot.querySelector<HTMLButtonElement>(
                       '#sendReplyButton')!.click();

    const [taskId, response] =
        await taskListHandler.whenCalled('answerUserRequest');
    assertEquals(8, taskId);
    assertDeepEquals(
        {
          requestId: 22,
          data: {reply: {payload: {replyText: 'Side gate'}}},
        },
        response);
  });

  test(
      'preserves reply draft across task switch unmount and remount',
      async () => {
        taskListRemote.onTasksSnapshot([
          createTask({
            id: 8,
            lifecycle: Lifecycle.kNeedsUser,
            userRequest: createUserRequest({
              id: 23,
              kind: UserRequestKind.kReply,
              allowsFreeText: true,
            }),
          }),
          createTask({id: 9, lifecycle: Lifecycle.kRunning}),
        ]);
        sidePanelRemote.onSelectedTaskChanged(8);
        await taskListRemote.$.flushForTesting();
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();

        let card = app.shadowRoot.querySelector<ActorTaskPromptCardElement>(
            'actor-task-prompt-card');
        assertTrue(!!card);
        let input =
            card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
        assertTrue(!!input);
        input.value = 'Draft reply';
        input.dispatchEvent(new Event('input'));
        await microtasksFinished();

        // Switch away to a running task (unmounts the prompt card) and back.
        sidePanelRemote.onSelectedTaskChanged(9);
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();
        assertEquals(
            null, app.shadowRoot.querySelector('actor-task-prompt-card'));

        sidePanelRemote.onSelectedTaskChanged(8);
        await sidePanelRemote.$.flushForTesting();
        await microtasksFinished();
        card = app.shadowRoot.querySelector<ActorTaskPromptCardElement>(
            'actor-task-prompt-card');
        assertTrue(!!card);
        input = card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
        assertTrue(!!input);
        assertEquals('Draft reply', input.value);

        // Once the prompt clears, a future task reuse starts with an empty
        // draft.
        taskListRemote.onTaskUpdated(createTask({
          id: 8,
          lifecycle: Lifecycle.kRunning,
          userRequest: null,
        }));
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        taskListRemote.onTaskUpdated(createTask({
          id: 8,
          lifecycle: Lifecycle.kNeedsUser,
          userRequest: createUserRequest({
            id: 23,
            kind: UserRequestKind.kReply,
            allowsFreeText: true,
          }),
        }));
        await taskListRemote.$.flushForTesting();
        await microtasksFinished();
        card = app.shadowRoot.querySelector<ActorTaskPromptCardElement>(
            'actor-task-prompt-card');
        assertTrue(!!card);
        input = card.shadowRoot.querySelector<HTMLInputElement>('#replyInput');
        assertTrue(!!input);
        assertEquals('', input.value);
      });

  test('hides prompt card for passive or non-answerable requests', async () => {
    const hiddenCases: UserRequest[] = [
      createUserRequest({id: 0}),
      createUserRequest({
        id: 1,
        kind: UserRequestKind.kReply,
        options: [],
        allowsFreeText: false,
      }),
      createUserRequest({id: 2, kind: UserRequestKind.kActOnPage}),
      createUserRequest({id: 3, kind: UserRequestKind.kOther}),
    ];

    for (const userRequest of hiddenCases) {
      taskListRemote.onTasksSnapshot([createTask({
        id: 1,
        lifecycle: Lifecycle.kNeedsUser,
        userRequest,
      })]);
      await taskListRemote.$.flushForTesting();
      await microtasksFinished();
      assertEquals(
          null, app.shadowRoot.querySelector('actor-task-prompt-card'));
    }
  });

  test('unregisters listeners on disconnect', async () => {
    taskListRemote.onTasksSnapshot([
      createTask({id: 2, title: 'Order groceries', startTime: new Date(2000)}),
      createTask({id: 1, title: 'Book a flight', startTime: new Date(1000)}),
    ]);
    sidePanelRemote.onSelectedTaskChanged(1);
    await taskListRemote.$.flushForTesting();
    await sidePanelRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a flight', getTitle());

    app.remove();
    taskListRemote.onTaskUpdated(createTask(
        {id: 1, title: 'After disconnect', startTime: new Date(1000)}));
    sidePanelRemote.onSelectedTaskChanged(2);
    await taskListRemote.$.flushForTesting();
    await sidePanelRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('Book a flight', getTitle());
  });
});
